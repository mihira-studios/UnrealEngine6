// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreVmReconciler.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

// Pure logic — no pxr, no UObject, no stage. Everything here reads current truth from
// the injected ITheatreVmPrimSource and mutates FTheatreVmTree deterministically.

void FPendingChanges::Append(FPendingChanges&& Other)
{
	// Case-sensitive throughout (ADR-04) — the sets/maps carry case-sensitive KeyFuncs and
	// the rename dedupe compares explicitly; see the FPendingChanges doc comment.
	for (FString& Root : Other.ResyncRoots)
	{
		ResyncRoots.Add(MoveTemp(Root));
	}
	for (TPair<FString, TheatreVm::ENodeField>& Info : Other.InfoChanges)
	{
		InfoChanges.FindOrAdd(Info.Key) |= Info.Value;
	}
	for (TPair<FString, FString>& Hint : Other.RenameHints)
	{
		AddRenameHintUnique(RenameHints, MoveTemp(Hint.Key), MoveTemp(Hint.Value));
	}
	bStageLevelReset |= Other.bStageLevelReset;
}

void FPendingChanges::AddRenameHintUnique(TArray<TPair<FString, FString>>& Hints, FString&& OldPath, FString&& NewPath)
{
	const bool bAlreadyQueued = Hints.ContainsByPredicate(
		[&OldPath, &NewPath](const TPair<FString, FString>& Existing)
		{
			return Existing.Key.Equals(OldPath, ESearchCase::CaseSensitive)
				&& Existing.Value.Equals(NewPath, ESearchCase::CaseSensitive);
		});
	if (!bAlreadyQueued)
	{
		Hints.Emplace(MoveTemp(OldPath), MoveTemp(NewPath));
	}
}

namespace TheatreVmReconcilerImpl
{
	using namespace TheatreVm;
	// Using-DECLARATION on top of the directive: unity builds can pull the engine's global
	// ::FChange (transaction system, Misc/Change.h) into this TU via a neighboring cpp's
	// includes, and a directive alone then makes unqualified FChange ambiguous. The
	// declaration plants the name in THIS scope, which wins lookup unconditionally.
	using TheatreVm::FChange;

	/**
	 * Working state for one reconcile pass. Records accumulate into per-type buckets and
	 * are concatenated at the end in the ADR-03 rule-2 order: renames/moves → removes →
	 * adds → reorders → fields.
	 */
	struct FReconcileContext
	{
		FTheatreVmTree& Tree;
		const ITheatreVmPrimSource& Source;
		FTheatreVmReconcileOutcome& Outcome;

		TArray<FChange> RenameMoves;	// emitted in application order — positional OldPath/NewPath (ADR-03)
		TArray<FChange> Removes;
		TArray<FChange> Adds;			// parent-before-child by construction (rule 3)
		TArray<FChange> Reorders;

		// Rule 5: at most one FieldsChanged per node per batch — OR-ed here, emitted in
		// first-accrual order for determinism.
		TMap<FNodeId, ENodeField> FieldsByNode;
		TArray<FNodeId> FieldsOrder;

		// Nodes minted this batch — a fresh add never also gets a FieldsChanged (its
		// snapshot is the truth) and can never violate rule 6.
		TSet<FNodeId> AddedThisBatch;

		FReconcileContext(FTheatreVmTree& InTree, const ITheatreVmPrimSource& InSource, FTheatreVmReconcileOutcome& InOutcome)
			: Tree(InTree)
			, Source(InSource)
			, Outcome(InOutcome)
		{
		}
	};

	static void AccrueFields(FReconcileContext& Ctx, FNodeId Id, ENodeField Fields)
	{
		if (Fields == ENodeField::None || Ctx.AddedThisBatch.Contains(Id))
		{
			return;
		}
		ENodeField* Existing = Ctx.FieldsByNode.Find(Id);
		if (!Existing)
		{
			Ctx.FieldsOrder.Add(Id);
			Ctx.FieldsByNode.Add(Id, Fields);
		}
		else
		{
			*Existing |= Fields;
		}
	}

	/**
	 * Delta-compare a matched node's snapshot against a fresh read and accrue only real
	 * deltas (ADR-05 drain step 4; echo suppression falls out of this in step 4).
	 * Name/TypeName are deliberately NOT compared: name changes are rename records, and
	 * identity never survives a type change (pass-1/pass-2 both require type equality —
	 * the (parent, name, type) invariant, ADR-04).
	 */
	static void DeltaCompareFields(FReconcileContext& Ctx, FNodeId Id, const ITheatreVmPrimSource::FPrimRead& Read)
	{
		FNodeSnapshot& Snapshot = Ctx.Tree.Nodes.FindChecked(Id);
		ENodeField Delta = ENodeField::None;

		if (Snapshot.bHasAuthoredPayloads != Read.bHasAuthoredPayloads)
		{
			Snapshot.bHasAuthoredPayloads = Read.bHasAuthoredPayloads;
			Delta |= ENodeField::HasPayload;
		}
		if (Snapshot.bPayloadLoaded != Read.bPayloadLoaded)
		{
			Snapshot.bPayloadLoaded = Read.bPayloadLoaded;
			Delta |= ENodeField::PayloadLoaded;
		}
		if (Snapshot.bComputedVisible != Read.bComputedVisible)
		{
			Snapshot.bComputedVisible = Read.bComputedVisible;
			Delta |= ENodeField::ComputedVisible;
		}
		if (Snapshot.bIsCamera != Read.bIsCamera)
		{
			// Defensive only: type-stable identity makes a camera flip near-impossible.
			Snapshot.bIsCamera = Read.bIsCamera;
			Delta |= ENodeField::IsCamera;
		}
		if (Snapshot.bIsXformable != Read.bIsXformable)
		{
			// Defensive only, same reasoning as bIsCamera: identity requires type equality
			// (pass-1/pass-2 both match on (parent, name, type) — ADR-04), so a matched node's
			// Xformable-ness cannot change. Emitted rather than silently refreshed so the field
			// does not become another bHasVisibilityAttr (snapshot-refreshed, never signalled).
			Snapshot.bIsXformable = Read.bIsXformable;
			Delta |= ENodeField::IsXformable;
		}
		if (!Snapshot.TagColor.Equals(Read.TagColor, ESearchCase::CaseSensitive))
		{
			Snapshot.TagColor = Read.TagColor;
			Delta |= ENodeField::TagColor;
		}
		if (Snapshot.bHasVisibilityAttr != Read.bHasVisibilityAttr)
		{
			// Snapshot-only refresh — no ENodeField maps to imageable-ness.
			Snapshot.bHasVisibilityAttr = Read.bHasVisibilityAttr;
		}

		AccrueFields(Ctx, Id, Delta);
	}

	/** Depth-first snapshot collection + map/index removal for a subtree. */
	static void CollectRemovedRecursive(FReconcileContext& Ctx, FNodeId Id)
	{
		TArray<FNodeId> Children;
		if (const TArray<FNodeId>* Found = Ctx.Tree.ChildrenById.Find(Id))
		{
			Children = *Found;
		}
		for (const FNodeId ChildId : Children)
		{
			CollectRemovedRecursive(Ctx, ChildId);
		}

		FNodeSnapshot Snapshot;
		if (Ctx.Tree.Nodes.RemoveAndCopyValue(Id, Snapshot))
		{
			Ctx.Tree.PathToId.Remove(Snapshot.Path);
			// Removed-node snapshots stay queryable via FindRemovedNode for the duration of
			// the broadcast (ADR-03 teardown exception; excluded for StoreReset by the caller).
			Ctx.Outcome.RemovedNodes.Add(Id, MoveTemp(Snapshot));
		}
		Ctx.Tree.ChildrenById.Remove(Id);
		// Rule 5/6 hygiene: a removed node must not also carry a FieldsChanged record.
		Ctx.FieldsByNode.Remove(Id);
	}

	/**
	 * Remove a subtree. Emits ONE NodeRemoved for the root only (rule 4 minimality);
	 * descendants are implied. bDetachFromParent is false when the caller rebuilds the
	 * parent's child array wholesale (ReconcileChildren).
	 */
	static void RemoveSubtree(FReconcileContext& Ctx, FNodeId Id, bool bDetachFromParent)
	{
		const FNodeSnapshot* Snapshot = Ctx.Tree.Nodes.Find(Id);
		if (!Snapshot)
		{
			return;
		}
		const FNodeId ParentId = Snapshot->Parent;

		CollectRemovedRecursive(Ctx, Id);

		if (bDetachFromParent && ParentId != InvalidNodeId)
		{
			if (TArray<FNodeId>* Siblings = Ctx.Tree.ChildrenById.Find(ParentId))
			{
				Siblings->Remove(Id);
			}
		}

		FChange Change;
		Change.Type = EChangeType::NodeRemoved;
		Change.Node = Id;
		Ctx.Removes.Add(MoveTemp(Change));
	}

	/**
	 * Mint a fresh node for Read under ParentId and materialize its subtree fully
	 * (step-3 policy: no bindings drive laziness until step 5). Emits NodeAdded records
	 * parent-before-child (rule 3). Does NOT insert into the parent's child array — the
	 * caller owns sibling order.
	 */
	static FNodeId AddSubtree(FReconcileContext& Ctx, const ITheatreVmPrimSource::FPrimRead& Read, FNodeId ParentId, int32 IndexInParent)
	{
		const FNodeId Id = Ctx.Tree.NextNodeId++;

		FNodeSnapshot Snapshot;
		Snapshot.Id = Id;
		Snapshot.Parent = ParentId;
		Snapshot.Path = Read.Path;
		Snapshot.Name = Read.Name;
		Snapshot.TypeName = Read.TypeName;
		Snapshot.bHasAuthoredPayloads = Read.bHasAuthoredPayloads;
		Snapshot.bPayloadLoaded = Read.bPayloadLoaded;
		Snapshot.bComputedVisible = Read.bComputedVisible;
		Snapshot.bHasVisibilityAttr = Read.bHasVisibilityAttr;
		Snapshot.bIsCamera = Read.bIsCamera;
		Snapshot.bIsXformable = Read.bIsXformable;
		Snapshot.TagColor = Read.TagColor;
		Snapshot.bIsPseudoRoot = Read.Path == TEXT("/");

		Ctx.Tree.PathToId.Add(Read.Path, Id);
		Ctx.Tree.Nodes.Add(Id, MoveTemp(Snapshot));
		Ctx.AddedThisBatch.Add(Id);

		FChange Change;
		Change.Type = EChangeType::NodeAdded;
		Change.Node = Id;
		Change.NewParent = ParentId;
		Change.IndexInParent = IndexInParent;
		Ctx.Adds.Add(MoveTemp(Change));

		TArray<ITheatreVmPrimSource::FPrimRead> ChildReads;
		Ctx.Source.ReadChildren(Read.Path, ChildReads);

		TArray<FNodeId> ChildIds;
		ChildIds.Reserve(ChildReads.Num());
		for (int32 ChildIndex = 0; ChildIndex < ChildReads.Num(); ++ChildIndex)
		{
			ChildIds.Add(AddSubtree(Ctx, ChildReads[ChildIndex], Id, ChildIndex));
		}
		// Assign after recursion — ChildrenById may rehash during the recursive adds.
		Ctx.Tree.ChildrenById.Add(Id, MoveTemp(ChildIds));

		return Id;
	}

	/**
	 * Rewrite PathToId + snapshot paths for a node and its materialized descendants after
	 * a rename/move (ADR-04: rename hints remap the renamed path and all descendant paths
	 * by prefix; IDs untouched). Walks the subtree via ChildrenById — never a prefix scan
	 * of the index — so sibling names that are prefixes of each other (/Rock vs /Rock2)
	 * can never be corrupted.
	 */
	static void RemapSubtreePaths(FReconcileContext& Ctx, FNodeId Id, const FString& OldRootPath, const FString& NewRootPath)
	{
		FNodeSnapshot& Snapshot = Ctx.Tree.Nodes.FindChecked(Id);
		Ctx.Tree.PathToId.Remove(Snapshot.Path);
		Ctx.Tree.PathToId.Add(NewRootPath, Id);
		Snapshot.Path = NewRootPath;
		Snapshot.Name = FName(*TheatreVmPaths::LeafName(NewRootPath));

		struct FWalker
		{
			FReconcileContext& Ctx;
			const FString& OldRootPath;
			const FString& NewRootPath;

			void Descend(FNodeId NodeId)
			{
				TArray<FNodeId> Children;
				if (const TArray<FNodeId>* Found = Ctx.Tree.ChildrenById.Find(NodeId))
				{
					Children = *Found;
				}
				for (const FNodeId ChildId : Children)
				{
					FNodeSnapshot& ChildSnapshot = Ctx.Tree.Nodes.FindChecked(ChildId);
					// Every stored descendant path begins with OldRootPath (single-prefix
					// substitution — never compounds across depths).
					FString NewChildPath = NewRootPath + ChildSnapshot.Path.Mid(OldRootPath.Len());
					Ctx.Tree.PathToId.Remove(ChildSnapshot.Path);
					Ctx.Tree.PathToId.Add(NewChildPath, ChildId);
					ChildSnapshot.Path = MoveTemp(NewChildPath);
					Descend(ChildId);
				}
			}
		};
		FWalker{Ctx, OldRootPath, NewRootPath}.Descend(Id);
	}

	/**
	 * Two-phase pass-2 path-rewrite support (ReconcileChildren). Pass 2 can cross-pair
	 * siblings such that one pair's NewPath equals ANOTHER matched node's CURRENT path —
	 * e.g. an external name swap of different-typed siblings (/w/foo:Xform ↔ /w/bar:Camera)
	 * arriving as one coarse resync with no hints. Applying RemapSubtreePaths per pair
	 * would let remap #1's TMap::Add overwrite the other node's live index entry, and
	 * remap #2's Remove would then delete the entry remap #1 just wrote — a live node's
	 * path vanishing from PathToId. Instead the caller COLLECTS every (node → new path)
	 * rewrite across ALL pairs (roots + materialized descendants), removes ALL old keys,
	 * then adds ALL new keys: old paths are pairwise unique (distinct live nodes) and new
	 * paths are pairwise unique (distinct new-read sibling names and their disjoint
	 * subtrees), so the batched application is collision-free.
	 */
	struct FPathRemap
	{
		FNodeId Id = InvalidNodeId;
		FString NewPath;
		bool bIsSubtreeRoot = false;
	};

	/** Read-only collection pass: touches neither PathToId nor the snapshots. */
	static void CollectSubtreeRemaps(
		FReconcileContext& Ctx, FNodeId Id, const FString& OldRootPath, const FString& NewRootPath, TArray<FPathRemap>& Out)
	{
		Out.Add({Id, NewRootPath, /*bIsSubtreeRoot*/ true});

		struct FWalker
		{
			FReconcileContext& Ctx;
			const FString& OldRootPath;
			const FString& NewRootPath;
			TArray<FPathRemap>& Out;

			void Descend(FNodeId NodeId)
			{
				if (const TArray<FNodeId>* Children = Ctx.Tree.ChildrenById.Find(NodeId))
				{
					for (const FNodeId ChildId : *Children)
					{
						const FNodeSnapshot& ChildSnapshot = Ctx.Tree.Nodes.FindChecked(ChildId);
						// Every stored descendant path begins with OldRootPath (single-prefix
						// substitution — never compounds across depths).
						Out.Add({ChildId, NewRootPath + ChildSnapshot.Path.Mid(OldRootPath.Len()), /*bIsSubtreeRoot*/ false});
						Descend(ChildId);
					}
				}
			}
		};
		FWalker{Ctx, OldRootPath, NewRootPath, Out}.Descend(Id);
	}

	/**
	 * Apply one rename hint if it is currently applicable. Pure index remap — no source
	 * reads (ADR-05 drain step 4). Returns false when the hint cannot apply yet/at all
	 * (old path unknown, target path occupied by another node, cross-parent target not
	 * materialized); the caller retries via the fixpoint loop and ultimately drops it —
	 * the accompanying resync roots then produce the honest remove/add outcome.
	 */
	static bool TryApplyRenameHint(FReconcileContext& Ctx, const FString& OldPath, const FString& NewPath,
		TArray<FNodeId>& OutCrossParentNewParents)
	{
		const FNodeId* FoundId = Ctx.Tree.PathToId.Find(OldPath);
		if (!FoundId)
		{
			return false;
		}
		const FNodeId Id = *FoundId;

		if (const FNodeId* Occupant = Ctx.Tree.PathToId.Find(NewPath))
		{
			// Target path occupied (pathological swap chains): refuse rather than corrupt
			// the index; the resync reconcile resolves it honestly.
			return *Occupant == Id;	   // old==new degenerates were filtered at collect; treat as applied
		}

		const FString OldParentPath = TheatreVmPaths::ParentPath(OldPath);
		const FString NewParentPath = TheatreVmPaths::ParentPath(NewPath);
		const bool bSameParent = OldParentPath.Equals(NewParentPath, ESearchCase::CaseSensitive);

		if (bSameParent)
		{
			RemapSubtreePaths(Ctx, Id, OldPath, NewPath);

			FChange Change;
			Change.Type = EChangeType::NodeRenamed;
			Change.Node = Id;
			Change.OldPath = OldPath;
			Change.NewPath = NewPath;
			Change.bIdentityCertain = true;
			Ctx.RenameMoves.Add(MoveTemp(Change));
			return true;
		}

		// Cross-parent hint ⇒ NodeMoved, not remove+add (ADR-04 M2 ruling).
		const FNodeId* NewParentIdPtr = Ctx.Tree.PathToId.Find(NewParentPath);
		if (!NewParentIdPtr)
		{
			return false;
		}
		// Copy before RemapSubtreePaths below: that call mutates PathToId (Remove+Add per
		// remapped node), and a pointer into the map only stays valid today because every
		// Add reuses a just-freed slot. Don't dereference the pointer past this line.
		const FNodeId NewParentId = *NewParentIdPtr;
		TArray<FNodeId>* NewSiblings = Ctx.Tree.ChildrenById.Find(NewParentId);
		if (!NewSiblings)
		{
			// New parent exists but its children were never materialized — hanging the node
			// there would break the lazy invariant. Drop the hint; the resync at the old
			// parent removes the row honestly.
			return false;
		}

		const FNodeId OldParentId = Ctx.Tree.Nodes.FindChecked(Id).Parent;
		if (TArray<FNodeId>* OldSiblings = Ctx.Tree.ChildrenById.Find(OldParentId))
		{
			OldSiblings->Remove(Id);
		}
		NewSiblings->Add(Id);
		Ctx.Tree.Nodes.FindChecked(Id).Parent = NewParentId;

		RemapSubtreePaths(Ctx, Id, OldPath, NewPath);

		FChange Change;
		Change.Type = EChangeType::NodeMoved;
		Change.Node = Id;
		Change.OldParent = OldParentId;
		Change.NewParent = NewParentId;
		// Appended at the end during the read-free remap — positionally true for this
		// record. The notice stream resyncs the moved prim's old/new paths, NOT the new
		// parent, so nothing else guarantees the parent's sibling order this drain:
		// Reconcile() injects OutCrossParentNewParents into the resync roots, and the
		// two-pass reconcile there rebuilds the child array in stage order (pass 1 matches
		// everything — zero identity churn), emitting ChildrenReordered later in the SAME
		// batch if this append position was wrong.
		Change.IndexInParent = Ctx.Tree.ChildrenById.FindChecked(NewParentId).Num() - 1;
		Change.OldPath = OldPath;
		Change.NewPath = NewPath;
		Change.bIdentityCertain = true;
		Ctx.RenameMoves.Add(MoveTemp(Change));
		OutCrossParentNewParents.Add(NewParentId);
		return true;
	}

	/**
	 * Phase A — rename hints. Application order: deepest OldPath first, then case-sensitive
	 * lexicographic (determinism), with a fixpoint retry so ancestor+descendant renames
	 * converge regardless of notice-map arrival order. Records are emitted in ACTUAL
	 * application order, which is what makes their OldPath/NewPath positional per ADR-03
	 * (each record's paths are correct assuming all earlier records applied).
	 */
	static void ApplyRenameHints(FReconcileContext& Ctx, TArray<TPair<FString, FString>>&& Hints,
		TArray<FNodeId>& OutCrossParentNewParents)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FTheatreVmReconciler::ApplyRenameHints);

		Hints.Sort(
			[](const TPair<FString, FString>& A, const TPair<FString, FString>& B)
			{
				const int32 DepthA = TheatreVmPaths::Depth(A.Key);
				const int32 DepthB = TheatreVmPaths::Depth(B.Key);
				if (DepthA != DepthB)
				{
					return DepthA > DepthB;
				}
				return A.Key.Compare(B.Key, ESearchCase::CaseSensitive) < 0;
			});

		bool bProgress = true;
		while (bProgress && !Hints.IsEmpty())
		{
			bProgress = false;
			for (int32 Index = 0; Index < Hints.Num();)
			{
				if (TryApplyRenameHint(Ctx, Hints[Index].Key, Hints[Index].Value, OutCrossParentNewParents))
				{
					Hints.RemoveAt(Index);
					bProgress = true;
				}
				else
				{
					++Index;
				}
			}
		}

		for (const TPair<FString, FString>& Dropped : Hints)
		{
			UE_LOG(LogTheatreVm, Verbose, TEXT("Rename hint dropped (unresolvable): %s -> %s — resync reconcile will settle it"),
				*Dropped.Key, *Dropped.Value);
		}
	}

	// Forward declaration — mutual recursion with ReconcileSubtree.
	static void ReconcileChildren(FReconcileContext& Ctx, FNodeId ParentId, bool bRecurseMatched);

	/**
	 * Reconcile one materialized node against the source: field deltas on the node itself,
	 * then the full two-pass child reconcile, recursing into matched materialized children
	 * (the resync contract: the whole subtree may have arbitrarily changed).
	 */
	static void ReconcileSubtree(FReconcileContext& Ctx, FNodeId Id)
	{
		const FNodeSnapshot* Snapshot = Ctx.Tree.Nodes.Find(Id);
		if (!Snapshot)
		{
			return;
		}
		const FString Path = Snapshot->Path;

		ITheatreVmPrimSource::FPrimRead Read;
		if (!Ctx.Source.ReadPrim(Path, Read))
		{
			RemoveSubtree(Ctx, Id, /*bDetachFromParent*/ true);
			return;
		}

		if (!Snapshot->bIsPseudoRoot && Snapshot->TypeName != Read.TypeName)
		{
			// Retype in place: identity never survives a type change — the (parent, name,
			// type) invariant (ADR-04). Honest remove+add with a fresh ID (rule 6 holds:
			// two distinct nodes).
			const FNodeId ParentId = Snapshot->Parent;
			int32 IndexInParent = INDEX_NONE;
			if (const TArray<FNodeId>* Siblings = Ctx.Tree.ChildrenById.Find(ParentId))
			{
				IndexInParent = Siblings->IndexOfByKey(Id);
			}
			RemoveSubtree(Ctx, Id, /*bDetachFromParent*/ true);
			const FNodeId NewId = AddSubtree(Ctx, Read, ParentId, IndexInParent != INDEX_NONE ? IndexInParent : 0);
			if (TArray<FNodeId>* Siblings = Ctx.Tree.ChildrenById.Find(ParentId))
			{
				Siblings->Insert(NewId, FMath::Clamp(IndexInParent, 0, Siblings->Num()));
			}
			return;
		}

		DeltaCompareFields(Ctx, Id, Read);
		ReconcileChildren(Ctx, Id, /*bRecurseMatched*/ true);
	}

	static void ReconcileChildren(FReconcileContext& Ctx, FNodeId ParentId, bool bRecurseMatched)
	{
		const TArray<FNodeId>* MaterializedChildren = Ctx.Tree.ChildrenById.Find(ParentId);
		if (!MaterializedChildren)
		{
			// Lazy-children invariant (ADR-06 §B): never enumerate below an unmaterialized node.
			return;
		}
		const TArray<FNodeId> OldIds = *MaterializedChildren;	 // copy — the map mutates below
		const FString ParentPath = Ctx.Tree.Nodes.FindChecked(ParentId).Path;

		TArray<ITheatreVmPrimSource::FPrimRead> NewReads;
		Ctx.Source.ReadChildren(ParentPath, NewReads);

		TMap<FNodeId, int32> OldIndexById;
		OldIndexById.Reserve(OldIds.Num());
		for (int32 OldIndex = 0; OldIndex < OldIds.Num(); ++OldIndex)
		{
			OldIndexById.Add(OldIds[OldIndex], OldIndex);
		}

		TArray<FNodeId> NewToId;
		NewToId.Init(InvalidNodeId, NewReads.Num());
		TBitArray<> OldMatched(false, OldIds.Num());

		// Pass 1 — same path (⟺ same name under this parent, case-sensitive via PathToId)
		// AND same type. Identity never survives a type change (ADR-04's (parent, name,
		// type) survival rule; de-risk §6's "(parent, name, typeName) first").
		for (int32 NewIndex = 0; NewIndex < NewReads.Num(); ++NewIndex)
		{
			if (const FNodeId* Found = Ctx.Tree.PathToId.Find(NewReads[NewIndex].Path))
			{
				const int32* OldIndex = OldIndexById.Find(*Found);
				if (OldIndex && !OldMatched[*OldIndex]
					&& Ctx.Tree.Nodes.FindChecked(*Found).TypeName == NewReads[NewIndex].TypeName)
				{
					NewToId[NewIndex] = *Found;
					OldMatched[*OldIndex] = true;
				}
			}
		}

		// Pass 2 — (TypeName, ordinal) among the unmatched: catches same-parent renames
		// without hints. Pairing decisions here; remaps applied after removals below so a
		// pass-2 target path freed by a removal never transiently collides in PathToId.
		TMap<FName, TArray<int32>> UnmatchedOldByType;
		for (int32 OldIndex = 0; OldIndex < OldIds.Num(); ++OldIndex)
		{
			if (!OldMatched[OldIndex])
			{
				UnmatchedOldByType.FindOrAdd(Ctx.Tree.Nodes.FindChecked(OldIds[OldIndex]).TypeName).Add(OldIndex);
			}
		}
		TArray<TPair<int32, int32>> OrdinalPairs;	 // (new index, old index) in new-read order
		TMap<FName, int32> OrdinalCursor;
		for (int32 NewIndex = 0; NewIndex < NewReads.Num(); ++NewIndex)
		{
			if (NewToId[NewIndex] != InvalidNodeId)
			{
				continue;
			}
			if (const TArray<int32>* Candidates = UnmatchedOldByType.Find(NewReads[NewIndex].TypeName))
			{
				int32& Cursor = OrdinalCursor.FindOrAdd(NewReads[NewIndex].TypeName);
				if (Cursor < Candidates->Num())
				{
					const int32 OldIndex = (*Candidates)[Cursor++];
					OldMatched[OldIndex] = true;
					NewToId[NewIndex] = OldIds[OldIndex];
					OrdinalPairs.Emplace(NewIndex, OldIndex);
				}
			}
		}

		// Removals first (rule 4 minimality; also frees paths for the pass-2 remaps).
		for (int32 OldIndex = 0; OldIndex < OldIds.Num(); ++OldIndex)
		{
			if (!OldMatched[OldIndex])
			{
				RemoveSubtree(Ctx, OldIds[OldIndex], /*bDetachFromParent*/ false);
			}
		}

		// Pass-2 remaps + NodeRenamed records (uncertain identity), in new-read order.
		// Applied TWO-PHASE across ALL pairs (see FPathRemap): the removals above only
		// freed paths vacated by REMOVED siblings; when pass 2 cross-pairs siblings into
		// each other's old names (different-typed name swap), only remove-all-old-keys-
		// then-add-all-new-keys keeps PathToId bijective. The records stay positionally
		// true per ADR-03 because they are per-NODE: within this group no earlier record
		// renames a later record's node, so each record's OldPath is its node's true path
		// at its position and NewPath its true path immediately after. For a simultaneous
		// swap, path uniqueness across two DIFFERENT nodes holds only at batch boundaries —
		// a pure path-prefix mirror cannot disambiguate a 2-cycle, which is why these
		// records carry bIdentityCertain = false (ADR-03 licenses such consumers to treat
		// them as remove+add).
		TArray<FPathRemap> PendingRemaps;
		for (const TPair<int32, int32>& Pair : OrdinalPairs)
		{
			const FNodeId Id = OldIds[Pair.Value];
			const FString OldPath = Ctx.Tree.Nodes.FindChecked(Id).Path;
			const FString& NewPath = NewReads[Pair.Key].Path;
			CollectSubtreeRemaps(Ctx, Id, OldPath, NewPath, PendingRemaps);

			FChange Change;
			Change.Type = EChangeType::NodeRenamed;
			Change.Node = Id;
			Change.OldPath = OldPath;
			Change.NewPath = NewPath;
			Change.bIdentityCertain = false;	// reconciler-matched, not hint-driven (ADR-03/ADR-04)
			Ctx.RenameMoves.Add(MoveTemp(Change));
		}
		// Phase 1 — remove every old key while the snapshots still hold the old paths.
		for (const FPathRemap& Remap : PendingRemaps)
		{
			Ctx.Tree.PathToId.Remove(Ctx.Tree.Nodes.FindChecked(Remap.Id).Path);
		}
		// Phase 2 — add every new key and rewrite the snapshots (root leaf-name included).
		for (FPathRemap& Remap : PendingRemaps)
		{
			FNodeSnapshot& Snapshot = Ctx.Tree.Nodes.FindChecked(Remap.Id);
			Ctx.Tree.PathToId.Add(Remap.NewPath, Remap.Id);
			Snapshot.Path = MoveTemp(Remap.NewPath);
			if (Remap.bIsSubtreeRoot)
			{
				Snapshot.Name = FName(*TheatreVmPaths::LeafName(Snapshot.Path));
			}
		}

		// Adds (fresh IDs, fully materialized, records parent-before-child).
		for (int32 NewIndex = 0; NewIndex < NewReads.Num(); ++NewIndex)
		{
			if (NewToId[NewIndex] == InvalidNodeId)
			{
				NewToId[NewIndex] = AddSubtree(Ctx, NewReads[NewIndex], ParentId, NewIndex);
			}
		}

		// Reorder detection: relative order of SURVIVING children, old vs new (adds/removes
		// alone are not a reorder).
		TArray<FNodeId> SurvivorsOldOrder;
		for (int32 OldIndex = 0; OldIndex < OldIds.Num(); ++OldIndex)
		{
			if (OldMatched[OldIndex])
			{
				SurvivorsOldOrder.Add(OldIds[OldIndex]);
			}
		}
		TArray<FNodeId> SurvivorsNewOrder;
		for (const FNodeId Id : NewToId)
		{
			if (!Ctx.AddedThisBatch.Contains(Id))
			{
				SurvivorsNewOrder.Add(Id);
			}
		}
		if (SurvivorsOldOrder != SurvivorsNewOrder)
		{
			FChange Change;
			Change.Type = EChangeType::ChildrenReordered;
			Change.Node = ParentId;
			Ctx.Reorders.Add(MoveTemp(Change));
		}

		Ctx.Tree.ChildrenById.FindChecked(ParentId) = NewToId;

		// Field deltas + recursion for matched children (we already hold their reads).
		for (int32 NewIndex = 0; NewIndex < NewReads.Num(); ++NewIndex)
		{
			const FNodeId Id = NewToId[NewIndex];
			if (Ctx.AddedThisBatch.Contains(Id))
			{
				continue;
			}
			DeltaCompareFields(Ctx, Id, NewReads[NewIndex]);
			if (bRecurseMatched)
			{
				ReconcileChildren(Ctx, Id, /*bRecurseMatched*/ true);
			}
		}
	}

	/**
	 * ADR-07 visibility cascade: recompute resolved visibility for the node and descend
	 * only where the value actually flipped (an unchanged node pins its subtree's resolved
	 * values — the "directional cascade" that replaces the legacy ancestor-walk refresh).
	 */
	static void VisibilityCascade(FReconcileContext& Ctx, FNodeId Id)
	{
		const FNodeSnapshot* Snapshot = Ctx.Tree.Nodes.Find(Id);
		if (!Snapshot)
		{
			return;
		}
		ITheatreVmPrimSource::FPrimRead Read;
		if (!Ctx.Source.ReadPrim(Snapshot->Path, Read))
		{
			return;	   // gone — a covering resync (or the next one) owns structure
		}
		if (Snapshot->bComputedVisible == Read.bComputedVisible)
		{
			return;	   // pinned: descendants' resolved values cannot have changed from this edit
		}

		Ctx.Tree.Nodes.FindChecked(Id).bComputedVisible = Read.bComputedVisible;
		AccrueFields(Ctx, Id, ENodeField::ComputedVisible);

		TArray<FNodeId> Children;
		if (const TArray<FNodeId>* Found = Ctx.Tree.ChildrenById.Find(Id))
		{
			Children = *Found;
		}
		for (const FNodeId ChildId : Children)
		{
			VisibilityCascade(Ctx, ChildId);
		}
	}

	/** Concatenate the buckets in the ADR-03 rule-2 order. */
	static void AssembleBatch(FReconcileContext& Ctx)
	{
		TArray<FChange>& Out = Ctx.Outcome.Changes;
		Out.Reserve(Ctx.RenameMoves.Num() + Ctx.Removes.Num() + Ctx.Adds.Num() + Ctx.Reorders.Num() + Ctx.FieldsOrder.Num());
		Out.Append(MoveTemp(Ctx.RenameMoves));
		Out.Append(MoveTemp(Ctx.Removes));
		Out.Append(MoveTemp(Ctx.Adds));
		Out.Append(MoveTemp(Ctx.Reorders));
		for (const FNodeId Id : Ctx.FieldsOrder)
		{
			// Entries can vanish (node removed after fields accrued) — FieldsByNode is the truth.
			if (const ENodeField* Fields = Ctx.FieldsByNode.Find(Id))
			{
				FChange Change;
				Change.Type = EChangeType::FieldsChanged;
				Change.Node = Id;
				Change.Fields = *Fields;
				Out.Add(MoveTemp(Change));
			}
		}
	}
}	 // namespace TheatreVmReconcilerImpl

FTheatreVmReconcileOutcome FTheatreVmReconciler::Reconcile(
	FTheatreVmTree& Tree, const ITheatreVmPrimSource& Source, FPendingChanges&& Pending)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FTheatreVmReconciler::Reconcile);
	using namespace TheatreVmReconcilerImpl;

	FTheatreVmReconcileOutcome Outcome;
	FReconcileContext Ctx(Tree, Source, Outcome);

	ensureMsgf(!Pending.bStageLevelReset,
		TEXT("Stage-level resets must route through ReconcileFullTree (ADR-04 B1), not the scoped reconcile"));

	// Phase A — rename hints: pure index remap, no reads (ADR-05 step 4).
	TArray<TheatreVm::FNodeId> CrossParentNewParents;
	ApplyRenameHints(Ctx, MoveTemp(Pending.RenameHints), CrossParentNewParents);

	// A cross-parent hint appended the moved node to its new parent's child array, and the
	// notice stream resyncs the moved prim's old/new paths — NOT the new parent — so nothing
	// else guarantees that parent's sibling order this drain. Inject each such parent as a
	// resync root: the two-pass reconcile below rebuilds its child array in stage order
	// (pass 1 matches everything — zero identity churn) and emits ChildrenReordered in the
	// same batch if the append position was wrong. Resolved by ID, not by remembered path:
	// a later hint in the same fixpoint may have renamed the parent itself.
	for (const TheatreVm::FNodeId ParentId : CrossParentNewParents)
	{
		if (const TheatreVm::FNodeSnapshot* ParentSnapshot = Tree.Nodes.Find(ParentId))
		{
			Pending.ResyncRoots.Add(ParentSnapshot->Path);
		}
	}

	// Phase B — resync roots. Normalize first: drop roots covered by an ancestor root
	// (mirrors notice.h:363-369 subsumption). ResyncRoots iteration order is not
	// contractual, so normalization checks the SET (ancestor-prefix walks) and processing
	// order is made deterministic by a case-sensitive sort.
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FTheatreVmReconciler::ReconcileResyncRoots);

		TArray<FString> Roots;
		Roots.Reserve(Pending.ResyncRoots.Num());
		for (const FString& Root : Pending.ResyncRoots)
		{
			bool bCovered = false;
			FString Ancestor = TheatreVmPaths::ParentPath(Root);
			while (!Ancestor.IsEmpty())
			{
				if (Pending.ResyncRoots.Contains(Ancestor))
				{
					bCovered = true;
					break;
				}
				Ancestor = TheatreVmPaths::ParentPath(Ancestor);
			}
			if (!bCovered)
			{
				Roots.Add(Root);
			}
		}
		Roots.Sort(
			[](const FString& A, const FString& B)
			{
				return A.Compare(B, ESearchCase::CaseSensitive) < 0;
			});

		TSet<TheatreVm::FNodeId> ShallowReconciledParents;
		for (const FString& Root : Roots)
		{
			if (const TheatreVm::FNodeId* FoundId = Tree.PathToId.Find(Root))
			{
				ReconcileSubtree(Ctx, *FoundId);
			}
			else
			{
				// Root not in the tree (newly defined prim, or the old-path half of a rename
				// already remapped/settled). Reconcile the deepest existing ancestor's child
				// list WITHOUT recursing into matched children — the resync was scoped to the
				// missing path, so siblings are not covered (notice minimality). With full
				// materialization the first missing link's whole subtree is new and gets read
				// by the add path.
				FString Ancestor = TheatreVmPaths::ParentPath(Root);
				const TheatreVm::FNodeId* AncestorId = nullptr;
				while (!Ancestor.IsEmpty() && !(AncestorId = Tree.PathToId.Find(Ancestor)))
				{
					Ancestor = TheatreVmPaths::ParentPath(Ancestor);
				}
				if (!AncestorId)
				{
					continue;	 // no tree at all — nothing to scope against
				}
				bool bAlreadyReconciled = false;
				ShallowReconciledParents.Add(*AncestorId, &bAlreadyReconciled);
				if (!bAlreadyReconciled)
				{
					ReconcileChildren(Ctx, *AncestorId, /*bRecurseMatched*/ false);
				}
			}
		}

		// Phase C — info changes: drop entries at/under any surviving resync root (the
		// subtree re-read already refreshed them — ADR-05 subsumption), resolve the rest to
		// nodes and apply field-scoped deltas. Deterministic order via the same sort.
		TRACE_CPUPROFILER_EVENT_SCOPE(FTheatreVmReconciler::ApplyInfoChanges);

		TArray<FString> InfoPaths;
		InfoPaths.Reserve(Pending.InfoChanges.Num());
		for (const TPair<FString, TheatreVm::ENodeField>& Info : Pending.InfoChanges)
		{
			InfoPaths.Add(Info.Key);
		}
		InfoPaths.Sort(
			[](const FString& A, const FString& B)
			{
				return A.Compare(B, ESearchCase::CaseSensitive) < 0;
			});

		for (const FString& InfoPath : InfoPaths)
		{
			bool bCovered = false;
			for (const FString& Root : Roots)
			{
				if (InfoPath.Equals(Root, ESearchCase::CaseSensitive)
					|| TheatreVmPaths::IsProperDescendant(InfoPath, Root))
				{
					bCovered = true;
					break;
				}
			}
			if (bCovered)
			{
				continue;
			}

			const TheatreVm::FNodeId* FoundId = Tree.PathToId.Find(InfoPath);
			if (!FoundId)
			{
				continue;	 // unmaterialized or gone — nothing to update
			}

			const TheatreVm::ENodeField Fields = Pending.InfoChanges.FindChecked(InfoPath);
			if (EnumHasAnyFlags(Fields, TheatreVm::ENodeField::ComputedVisible))
			{
				// The ADR-07 downgrade classification: a visibility info change is a field
				// cascade, NEVER a structural reconcile. (The collector-side property-path
				// downgrade that produces this input lands in step 4.)
				VisibilityCascade(Ctx, *FoundId);
			}
			if (EnumHasAnyFlags(Fields, ~TheatreVm::ENodeField::ComputedVisible))
			{
				ITheatreVmPrimSource::FPrimRead Read;
				if (Ctx.Source.ReadPrim(InfoPath, Read))
				{
					DeltaCompareFields(Ctx, *FoundId, Read);
				}
			}
		}
	}

	AssembleBatch(Ctx);
	return Outcome;
}

void FTheatreVmReconciler::ReconcileFullTree(
	FTheatreVmTree& Tree, const ITheatreVmPrimSource& Source, TArray<TPair<FString, FString>>&& RenameHints)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FTheatreVmReconciler::ReconcileFullTree);
	using namespace TheatreVmReconcilerImpl;

	// Granular records are intentionally discarded: a StoreReset batch carries exactly one
	// record (ADR-03 rule 1) and FindRemovedNode is defined to return nullptr for every ID
	// during a StoreReset broadcast (the teardown exception excludes resets).
	FTheatreVmReconcileOutcome Discarded;
	FReconcileContext Ctx(Tree, Source, Discarded);

	ITheatreVmPrimSource::FPrimRead RootRead;
	if (!Source.ReadPrim(TEXT("/"), RootRead))
	{
		Tree.Reset();
		return;
	}

	if (Tree.RootId == TheatreVm::InvalidNodeId)
	{
		// Fresh attach (or post-Reset() after a stage-identity change): every node minted fresh.
		Tree.RootId = AddSubtree(Ctx, RootRead, TheatreVm::InvalidNodeId, 0);
	}
	else
	{
		// Same-stage reset (R8/B1): "the same two-pass reconciler" includes the phase-A
		// hint remap, applied against the OLD tree before any re-read — a rename/move
		// coalesced into the same drain as the reset still preserves the IDs the hint
		// preserves (pass 2 alone cannot rescue a cross-parent move). Cross-parent
		// new-parent resyncs are irrelevant here: the full-tree pass rebuilds every
		// materialized child array anyway.
		TArray<TheatreVm::FNodeId> UnusedCrossParentNewParents;
		ApplyRenameHints(Ctx, MoveTemp(RenameHints), UnusedCrossParentNewParents);

		// The pseudo-root always matches itself; everything below runs the two-pass
		// reconcile, so IDs survive wherever (parent, name, type) does.
		ReconcileChildren(Ctx, Tree.RootId, /*bRecurseMatched*/ true);
	}
}
