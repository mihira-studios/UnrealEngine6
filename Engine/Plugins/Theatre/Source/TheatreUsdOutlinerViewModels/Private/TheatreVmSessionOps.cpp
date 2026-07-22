// Copyright Mihira Visual Labs Pvt Ltd.

// Session-state mutation ops (migration step 4, ADR-07 / R5 split-by-weight):
// FTheatreUsdStageVm::SetVisibility / SetPayloadLoaded and their sync-engine internals.
//
// Contract (ADR-07, normative):
//   - Synchronous direct C++ inside the sync layer — never a Python round-trip
//     (acceptance criterion 4: perceived latency identical to today's direct pxr calls).
//   - ONE SdfChangeBlock per authoring op.
//   - The node snapshots are updated and ONE FieldsChanged batch is broadcast BEFORE the
//     method returns (delta-compared: only fields that actually flipped are emitted).
//   - Echo suppression: the op's own USD notice arrives later as a property-path resync
//     (visibility) or a prim resync (payload); the collector's ADR-07 downgrade plus the
//     reconciler's delta-compare then find ZERO field deltas and emit nothing — no echo
//     ledger, no suppression windows, no FScopedBlockNotices.
//   - Reentrancy (ADR-03 M1): calls from inside a broadcast fire ensureAlwaysMsgf and
//     defer FIFO; a deferred round's session-op effects coalesce into ONE follow-up
//     FieldsChanged batch (FlushDeferredMutations).
//
// Behavior parity flag (ADR-07, recorded not changed): like the legacy ToggleVisibility
// (TheatreUsdPrimViewModel.cpp:254-292), SetVisibility force-authors visibility on EVERY
// descendant imageable — stomping descendant opinions — and authors on the stage's
// CURRENT EDIT TARGET (the legacy code never redirected the edit target). "Session-state
// op" is ADR-07's op-weight category, not the USD session layer; revisiting either
// semantics is a separately-ratified behavior change.

#include "TheatreUsdStageSync.h"

#include "TheatreUsdStageVm.h"
#include "TheatreVmPrimSource.h"
#include "TheatreVmReconciler.h"
#include "TheatreVmTypes.h"

#include "USDStageActor.h"
#include "UsdWrappers/UsdStage.h"

#if USE_USD_SDK
#include "USDMemory.h"
#include "USDTypesConversion.h"

#include "USDIncludesStart.h"
#include "pxr/base/tf/token.h"
#include "pxr/usd/sdf/changeBlock.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/primRange.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdGeom/imageable.h"
#include "USDIncludesEnd.h"
#endif	  // USE_USD_SDK

namespace TheatreVmSessionOpsImpl
{
	/**
	 * Build the info-change delta a visibility edit implies, from PRE-edit snapshot state.
	 * MakeInvisible only affects the node's own subtree (descendants are force-authored),
	 * so the cascade root is the node itself. MakeVisible additionally force-authors
	 * ancestors visible (pxr semantics), so the cascade must start at the TOPMOST ancestor
	 * that was resolved-invisible before the edit — its flip re-reads everything below.
	 * The node's own path is always included as a second entry: if an ancestor
	 * unexpectedly pinned (authoring failed), the node's own delta is still evaluated.
	 * VisibilityCascade delta-compares, so overlapping entries can never double-emit
	 * (AccrueFields ORs per node — ADR-03 rule 5).
	 */
	static FPendingChanges BuildVisibilityDelta(
		const FTheatreVmTree& Tree, const TheatreVm::FNodeSnapshot& Snapshot, bool bVisible)
	{
		FPendingChanges Delta;
		Delta.InfoChanges.FindOrAdd(Snapshot.Path) |= TheatreVm::ENodeField::ComputedVisible;

		if (bVisible)
		{
			FString TopmostInvisibleAncestor;
			for (TheatreVm::FNodeId Walk = Snapshot.Parent; Walk != TheatreVm::InvalidNodeId;)
			{
				const TheatreVm::FNodeSnapshot* Ancestor = Tree.Nodes.Find(Walk);
				if (!Ancestor || Ancestor->bIsPseudoRoot)
				{
					break;
				}
				if (!Ancestor->bComputedVisible)
				{
					TopmostInvisibleAncestor = Ancestor->Path;
				}
				Walk = Ancestor->Parent;
			}
			if (!TopmostInvisibleAncestor.IsEmpty())
			{
				Delta.InfoChanges.FindOrAdd(TopmostInvisibleAncestor) |= TheatreVm::ENodeField::ComputedVisible;
			}
		}
		return Delta;
	}
}	 // namespace TheatreVmSessionOpsImpl

// =====================================================================================
// Sync-engine internals
// =====================================================================================

void FTheatreUsdStageSync::ApplySessionDelta(FPendingChanges&& Delta, const ITheatreVmPrimSource& Source)
{
	check(IsInGameThread());

	// Info-change-only pending by construction — Reconcile can therefore only produce
	// FieldsChanged records (no structural churn from a session op).
	FTheatreVmReconcileOutcome Outcome = FTheatreVmReconciler::Reconcile(Tree, Source, MoveTemp(Delta));
	if (Outcome.Changes.IsEmpty())
	{
		return;	   // edit was a resolved no-op — no empty batches (ADR-03)
	}

	if (bCoalescingDeferred)
	{
		// Deferred round: accrue into the round's single follow-up FieldsChanged batch
		// (FlushDeferredMutations emits it when the round ends — ADR-03).
		for (const TheatreVm::FChange& Change : Outcome.Changes)
		{
			if (!ensureMsgf(Change.Type == TheatreVm::EChangeType::FieldsChanged,
					TEXT("Session-op reconcile produced a non-FieldsChanged record (type %d) — dropped"),
					static_cast<int32>(Change.Type)))
			{
				continue;
			}
			if (TheatreVm::ENodeField* Existing = DeferredSessionFields.Find(Change.Node))
			{
				*Existing |= Change.Fields;
			}
			else
			{
				DeferredSessionFieldOrder.Add(Change.Node);
				DeferredSessionFields.Add(Change.Node, Change.Fields);
			}
		}
		return;
	}

	// Synchronous path: one FieldsChanged batch before the public method returns (ADR-07).
	// No removals are possible here, so nothing to prune — pass false rather than paying
	// the scan.
	BroadcastBatch(MoveTemp(Outcome), /*bSelectionPruned*/ false);
}

bool FTheatreUsdStageSync::SetVisibilityInternal(TheatreVm::FNodeId Id, bool bVisible)
{
	check(IsInGameThread());

	// Not Live ⇒ a stage transition is in flight (or teardown ran): the tree's snapshots
	// belong to the OLD stage, and authoring at their paths would hit whatever stage is
	// current now — a same-path prim on a freshly opened file. Refuse; the pending reset
	// would discard the mixed-state broadcast anyway.
	if (bTornDown.load(std::memory_order_relaxed) || AttachState.load() != ETheatreVmAttachState::Live)
	{
		UE_LOG(LogTheatreVm, Verbose, TEXT("SetVisibility(%llu): store not Live — refused"), Id);
		return false;
	}

	const TheatreVm::FNodeSnapshot* Snapshot = Tree.Nodes.Find(Id);
	if (!Snapshot || Snapshot->bIsPseudoRoot || !Snapshot->bHasVisibilityAttr)
	{
		// Stale ID, pseudo-root, or non-imageable: the edit is impossible (ADR-07 return
		// contract). Stale IDs are a normal transient — no ensure.
		UE_LOG(LogTheatreVm, Verbose, TEXT("SetVisibility(%llu): node gone or not imageable — no-op"), Id);
		return false;
	}

	// Delta computed from PRE-edit snapshot state (both backends).
	FPendingChanges Delta = TheatreVmSessionOpsImpl::BuildVisibilityDelta(Tree, *Snapshot, bVisible);

#if WITH_DEV_AUTOMATION_TESTS
	if (TestSessionBackend.IsSet())
	{
		if (!TestSessionBackend->Source || !TestSessionBackend->AuthorVisibility
			|| !TestSessionBackend->AuthorVisibility(*Snapshot, bVisible))
		{
			return false;
		}
		ApplySessionDelta(MoveTemp(Delta), *TestSessionBackend->Source);
		return true;
	}
#endif	  // WITH_DEV_AUTOMATION_TESTS

#if USE_USD_SDK
	AUsdStageActor* Actor = StageActorPtr.Get();
	UE::FUsdStage CurrentStage = Actor ? Actor->GetUsdStage() : UE::FUsdStage();
	if (!CurrentStage)
	{
		UE_LOG(LogTheatreVm, Verbose, TEXT("SetVisibility(%llu): no attached stage — no-op"), Id);
		return false;
	}

	{
		FScopedUsdAllocs UsdAllocs;

		pxr::UsdStageRefPtr PxrStage(CurrentStage);
		if (!PxrStage)
		{
			return false;
		}
		const pxr::UsdPrim Prim = PxrStage->GetPrimAtPath(UnrealToUsd::ConvertPath(*Snapshot->Path).Get());
		if (!pxr::UsdGeomImageable(Prim))
		{
			return false;
		}

		// Legacy-parity authoring (ADR-07 behavior flag): force-author every descendant
		// imageable, root included (UsdPrimRange yields the root first), inside ONE
		// SdfChangeBlock so the burst of notices coalesces into one collector append.
		pxr::SdfChangeBlock ChangeBlock;
		for (const pxr::UsdPrim& Descendant : pxr::UsdPrimRange(Prim))
		{
			if (pxr::UsdGeomImageable DescendantImageable{Descendant})
			{
				if (bVisible)
				{
					DescendantImageable.MakeVisible();
				}
				else
				{
					DescendantImageable.MakeInvisible();
				}
			}
		}
	}
	// The SdfChangeBlock closed above: the notices just hit the collector (synchronously,
	// this thread) and now sit pending. Update the snapshots + broadcast NOW; the pending
	// echo drains next pre-tick, delta-compares against these updated snapshots, and emits
	// nothing.

	// Source created AFTER the edit so its memo caches read post-edit composed state.
	const TUniquePtr<ITheatreVmPrimSource> Source = CreateTheatreUsdPrimSource(CurrentStage);
	if (!Source)
	{
		return false;
	}
	ApplySessionDelta(MoveTemp(Delta), *Source);
	return true;
#else
	UE_LOG(LogTheatreVm, Verbose, TEXT("SetVisibility(%llu): no USD SDK in this build — no-op"), Id);
	return false;
#endif	  // USE_USD_SDK
}

bool FTheatreUsdStageSync::SetPayloadLoadedInternal(TheatreVm::FNodeId Id, bool bLoaded)
{
	check(IsInGameThread());

	// Same stage-transition guard as SetVisibilityInternal — old-tree paths must not
	// author against whatever stage is current mid-transition.
	if (bTornDown.load(std::memory_order_relaxed) || AttachState.load() != ETheatreVmAttachState::Live)
	{
		UE_LOG(LogTheatreVm, Verbose, TEXT("SetPayloadLoaded(%llu): store not Live — refused"), Id);
		return false;
	}

	const TheatreVm::FNodeSnapshot* Snapshot = Tree.Nodes.Find(Id);
	if (!Snapshot || Snapshot->bIsPseudoRoot || !Snapshot->bHasAuthoredPayloads)
	{
		UE_LOG(LogTheatreVm, Verbose, TEXT("SetPayloadLoaded(%llu): node gone or has no authored payloads — no-op"), Id);
		return false;
	}

	// Synchronous truth is the PayloadLoaded field only; the load/unload's structural
	// fallout (children appearing/vanishing) is deliberately notice-confirmed — one truth
	// path for structure (R5), and its echo's field delta-compare finds bPayloadLoaded
	// already up to date.
	FPendingChanges Delta;
	Delta.InfoChanges.FindOrAdd(Snapshot->Path) |= TheatreVm::ENodeField::PayloadLoaded;

#if WITH_DEV_AUTOMATION_TESTS
	if (TestSessionBackend.IsSet())
	{
		if (!TestSessionBackend->Source || !TestSessionBackend->AuthorPayload
			|| !TestSessionBackend->AuthorPayload(*Snapshot, bLoaded))
		{
			return false;
		}
		ApplySessionDelta(MoveTemp(Delta), *TestSessionBackend->Source);
		return true;
	}
#endif	  // WITH_DEV_AUTOMATION_TESTS

#if USE_USD_SDK
	AUsdStageActor* Actor = StageActorPtr.Get();
	UE::FUsdStage CurrentStage = Actor ? Actor->GetUsdStage() : UE::FUsdStage();
	if (!CurrentStage)
	{
		UE_LOG(LogTheatreVm, Verbose, TEXT("SetPayloadLoaded(%llu): no attached stage — no-op"), Id);
		return false;
	}

	{
		FScopedUsdAllocs UsdAllocs;

		pxr::UsdStageRefPtr PxrStage(CurrentStage);
		if (!PxrStage)
		{
			return false;
		}
		pxr::UsdPrim Prim = PxrStage->GetPrimAtPath(UnrealToUsd::ConvertPath(*Snapshot->Path).Get());
		if (!Prim)
		{
			return false;
		}

		// No SdfChangeBlock here (the "one change block per op" rule targets multi-spec Sdf
		// AUTHORING): Load/Unload is a stage-session composition request that authors no Sdf
		// specs — a change block would be a no-op wrapper at best and would only delay the
		// recomposition the read-back below depends on. Parity with the legacy payload
		// checkbox (TheatreUsdStageTreeView.cpp:124-140, UE::FUsdPrim::Load/Unload).
		if (bLoaded)
		{
			Prim.Load(pxr::UsdLoadWithDescendants);
		}
		else
		{
			Prim.Unload();
		}
	}

	const TUniquePtr<ITheatreVmPrimSource> Source = CreateTheatreUsdPrimSource(CurrentStage);
	if (!Source)
	{
		return false;
	}
	ApplySessionDelta(MoveTemp(Delta), *Source);
	return true;
#else
	UE_LOG(LogTheatreVm, Verbose, TEXT("SetPayloadLoaded(%llu): no USD SDK in this build — no-op"), Id);
	return false;
#endif	  // USE_USD_SDK
}

// =====================================================================================
// FTheatreUsdStageVm — public session-op surface (game-thread-only)
// =====================================================================================

bool FTheatreUsdStageVm::SetVisibility(TheatreVm::FNodeId Id, bool bVisible)
{
	FTheatreUsdStageSync& SyncRef = GetSyncChecked();

	if (SyncRef.bBroadcasting)
	{
		// Contract violation: ensure (visible) and defer FIFO (survivable) — ADR-03 M1,
		// identical in all builds. ensureAlways so EVERY violation is visible (see
		// FlushDeferredMutations).
		ensureAlwaysMsgf(false, TEXT("SetVisibility called from inside a VM broadcast — deferring (ADR-03 reentrancy rule)"));
		if (!SyncRef.Tree.Nodes.Contains(Id))
		{
			return false;	 // known-stale target — nothing to defer
		}
		SyncRef.DeferredMutations.Add(
			[this, Id, bVisible]()
			{
				// 'this' outlives the queue: the sync engine (and its queue) is owned by
				// this store and only flushed while the store is alive, on the game thread.
				Sync->SetVisibilityInternal(Id, bVisible);
			});
		// Deferred: the edit applies (re-validated) right after the broadcast returns, in
		// the same drain. 'true' reports the deferral was accepted; per-node truth is the
		// follow-up batch.
		return true;
	}

	return SyncRef.SetVisibilityInternal(Id, bVisible);
}

bool FTheatreUsdStageVm::SetPayloadLoaded(TheatreVm::FNodeId Id, bool bLoaded)
{
	FTheatreUsdStageSync& SyncRef = GetSyncChecked();

	if (SyncRef.bBroadcasting)
	{
		ensureAlwaysMsgf(false, TEXT("SetPayloadLoaded called from inside a VM broadcast — deferring (ADR-03 reentrancy rule)"));
		if (!SyncRef.Tree.Nodes.Contains(Id))
		{
			return false;
		}
		SyncRef.DeferredMutations.Add(
			[this, Id, bLoaded]()
			{
				Sync->SetPayloadLoadedInternal(Id, bLoaded);
			});
		return true;
	}

	return SyncRef.SetPayloadLoadedInternal(Id, bLoaded);
}
