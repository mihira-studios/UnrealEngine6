// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// FTheatreVmReconciler — ADR-04 in full (migration step 3): path→ID identity index,
// rename-hint remap with descendant prefix rewrite, two-pass child matching,
// bIdentityCertain, and batch assembly honoring ADR-03 ordering rules 1-6.
//
// PURE LOGIC: no pxr, no UObject, no stage. The reconciler operates exclusively on the
// injected ITheatreVmPrimSource + FPendingChanges + FTheatreVmTree, is fully
// deterministic (no reliance on TSet/TMap iteration order — see the normalization and
// sorting notes below), and is unit-tested with a synthetic source (Tests/
// TheatreVmReconcilerTests.cpp, no live stage).
//
// Design sources (normative): .crew/design/02-architecture.md ADR-03 (batch contract,
// ordering rules, positional rename/move paths), ADR-04 (identity, two-pass matching,
// B1/M2 rulings), ADR-05 (drain algorithm step 4), ADR-07 (visibility field cascade),
// ADR-08 (budgets); .crew/design/01-usd-notice-diff-derisk.md §5/§6.

#include "CoreMinimal.h"

#include "TheatreVmPrimSource.h"
#include "TheatreVmTypes.h"

#include "USDSetUtils.h"

DECLARE_LOG_CATEGORY_EXTERN(LogTheatreVm, Log, All);

/**
 * Compact pending change-set built by the any-thread collector (ADR-05). This is the
 * reconciler's input contract. Never visible to panels; no USD reads happen while
 * building it.
 *
 * All path keying is CASE-SENSITIVE (ADR-04): USD paths are case-sensitive, and FString's
 * default operator==/TMap KeyFuncs are not — default containers would silently merge
 * /world/foo with /world/Foo (a lost structural update). Keep every container/predicate
 * case-sensitive.
 *
 * NOTE: ResyncRoots is a TSet — its iteration order is NOT contractual. The reconciler
 * does its own nested-root normalization and deterministic ordering; nothing may rely on
 * insertion order.
 */
struct FPendingChanges
{
	/** Minimality preserved from the notice — one root per resynced subtree (case-sensitive set). */
	UsdUtils::FCaseSensitiveStringSet ResyncRoots;

	/** Prim path → mapped snapshot field(s), case-sensitive keys. Unmapped info changes are dropped by the collector. */
	UsdUtils::TCaseSensitiveStringMap<TheatreVm::ENodeField> InfoChanges;

	/** Rename hints, old → new (variant selections stripped, deduped case-sensitively — de-risk §2.3). */
	TArray<TPair<FString, FString>> RenameHints;

	/** Root resync / reload / root-layer-stack sublayer edit: whole-tree re-read + reconcile. */
	bool bStageLevelReset = false;

	bool IsEmpty() const
	{
		return !bStageLevelReset && ResyncRoots.IsEmpty() && InfoChanges.IsEmpty() && RenameHints.IsEmpty();
	}

	void Append(FPendingChanges&& Other);

	/**
	 * Case-sensitive rename-hint dedupe (ADR-04). TArray::AddUnique would compare via
	 * TPair::operator== → FString::operator==, which is case-INsensitive and would merge
	 * hints for /world/foo and /world/Foo.
	 */
	static void AddRenameHintUnique(TArray<TPair<FString, FString>>& Hints, FString&& OldPath, FString&& NewPath);
};

/**
 * The VM tree + identity index the reconciler mutates and the store answers reads from.
 * Game-thread-only (owned by FTheatreUsdStageSync; standalone in reconciler tests).
 *
 * Materialization convention: a key present in ChildrenById (even with an empty array)
 * means that node's children have been materialized; an absent key means "children never
 * read" and the reconciler must not recurse there (the lazy-children invariant, ADR-06
 * §B). At step 3 the store materializes the full filtered tree — bindings that drive
 * laziness arrive at step 5 — but the reconciler honors the convention throughout.
 */
struct FTheatreVmTree
{
	/** Monotonic per store, never recycled, never reset — even across StoreReset/epoch (R2/ADR-04). */
	TheatreVm::FNodeId NextNodeId = 1;

	TheatreVm::FNodeId RootId = TheatreVm::InvalidNodeId;
	TMap<TheatreVm::FNodeId, TheatreVm::FNodeSnapshot> Nodes;
	TMap<TheatreVm::FNodeId, TArray<TheatreVm::FNodeId>> ChildrenById;
	UsdUtils::TCaseSensitiveStringMap<TheatreVm::FNodeId> PathToId;	   // case-sensitive per ADR-04

	/** Discards the tree WITHOUT matching (stage-identity change, ADR-04 B1). NextNodeId is deliberately kept. */
	void Reset()
	{
		RootId = TheatreVm::InvalidNodeId;
		Nodes.Reset();
		ChildrenById.Reset();
		PathToId.Reset();
	}
};

/** Result of a scoped reconcile: the ordered batch payload + removed-node snapshots. */
struct FTheatreVmReconcileOutcome
{
	/** Ordered per ADR-03 rules 2-5 (rule 1 does not apply — scoped outcomes never contain StoreReset). */
	TArray<TheatreVm::FChange> Changes;

	/**
	 * Snapshots of every node removed by this batch (subtree roots AND their descendants),
	 * kept queryable via FindRemovedNode for the duration of the broadcast only (ADR-03).
	 * Always empty for StoreReset reconciles — the teardown exception excludes resets.
	 */
	TMap<TheatreVm::FNodeId, TheatreVm::FNodeSnapshot> RemovedNodes;
};

class FTheatreVmReconciler
{
public:
	/**
	 * Scoped reconcile (ADR-05 drain step 4): rename-hint remap (with descendant prefix
	 * rewrite) → nested-root normalization → per-root two-pass subtree reconcile →
	 * info-change field deltas (visibility as a pruned cascade, ADR-07). The tree is fully
	 * updated on return; Outcome.Changes is ready to broadcast as one batch.
	 * Pending.bStageLevelReset must be false — the caller routes resets to ReconcileFullTree.
	 */
	static FTheatreVmReconcileOutcome Reconcile(
		FTheatreVmTree& Tree, const ITheatreVmPrimSource& Source, FPendingChanges&& Pending);

	/**
	 * Whole-tree reconcile for StoreReset paths (ADR-04 B1/R8). With a non-empty tree this
	 * runs the same two-pass matching from the pseudo-root down, so matched IDs — and the
	 * ID-keyed selection/expansion on them — survive same-stage resets. With an empty tree
	 * (fresh attach, or after Tree.Reset() on a stage-identity change) every node gets a
	 * fresh ID. Granular records are intentionally discarded: the batch is a single
	 * StoreReset record, and FindRemovedNode returns nullptr during reset broadcasts.
	 *
	 * RenameHints coalesced into the same drain as a same-stage reset are applied as the
	 * phase-A index remap against the OLD tree before any re-read — B1's "same two-pass
	 * reconciler" includes the hint remap, and pass 2 alone cannot rescue a cross-parent
	 * move (matching is per-parent), so dropping the hints would lose IDs the hint's
	 * letter preserves. Ignored on an empty tree (nothing to remap); callers on the
	 * stage-identity path pass nothing (hints from a discarded tree are meaningless).
	 */
	static void ReconcileFullTree(FTheatreVmTree& Tree, const ITheatreVmPrimSource& Source,
		TArray<TPair<FString, FString>>&& RenameHints = TArray<TPair<FString, FString>>());
};

/** Small path helpers shared by the reconciler, the sync layer, and the tests. Case-sensitive throughout. */
namespace TheatreVmPaths
{
	/** "/a/b" → "/a"; "/a" → "/"; "/" or "" → "" (no parent). */
	inline FString ParentPath(const FString& Path)
	{
		if (Path.Len() <= 1)
		{
			return FString();
		}
		int32 SlashIndex = INDEX_NONE;
		if (!Path.FindLastChar(TCHAR('/'), SlashIndex) || SlashIndex == 0)
		{
			return FString(TEXT("/"));
		}
		return Path.Left(SlashIndex);
	}

	/** "/a/b" → "b"; "/" → "". */
	inline FString LeafName(const FString& Path)
	{
		int32 SlashIndex = INDEX_NONE;
		if (Path.FindLastChar(TCHAR('/'), SlashIndex))
		{
			return Path.Mid(SlashIndex + 1);
		}
		return Path;
	}

	/** Boundary-aware, case-sensitive proper-descendant test: "/a" covers "/a/b", never "/ab". */
	inline bool IsProperDescendant(const FString& Path, const FString& AncestorPath)
	{
		if (AncestorPath == TEXT("/"))
		{
			return Path.Len() > 1 && Path[0] == TCHAR('/');
		}
		return Path.Len() > AncestorPath.Len()
			&& Path[AncestorPath.Len()] == TCHAR('/')
			&& FCString::Strncmp(*Path, *AncestorPath, AncestorPath.Len()) == 0;
	}

	/** Path depth (segment count) — "/" → 0, "/a" → 1, "/a/b" → 2. */
	inline int32 Depth(const FString& Path)
	{
		int32 Count = 0;
		for (const TCHAR Ch : Path)
		{
			if (Ch == TCHAR('/'))
			{
				++Count;
			}
		}
		return (Path.Len() <= 1) ? 0 : Count;
	}
}
