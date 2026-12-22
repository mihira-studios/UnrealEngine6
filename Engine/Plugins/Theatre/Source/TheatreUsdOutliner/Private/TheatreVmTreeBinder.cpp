// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/TheatreVmTreeBinder.h"

#include "TheatreUsdStageVm.h"
#include "TheatreVmBinding.h"

FTheatreVmTreeBinder::FTheatreVmTreeBinder(
	TSharedRef<FTheatreVmBinding> InBinding,
	FRequestRefreshFn InRequestRefresh,
	FSetItemExpansionFn InSetItemExpansion)
	: RequestRefreshFn(MoveTemp(InRequestRefresh))
	, SetItemExpansionFn(MoveTemp(InSetItemExpansion))
	, LiveBinding(InBinding)
{
	const TWeakPtr<FTheatreUsdStageVm> WeakStore = InBinding->GetStore();
	GetChildrenFn = [WeakStore](TheatreVm::FNodeId Id, TArray<TheatreVm::FNodeId>& Out)
	{
		if (const TSharedPtr<FTheatreUsdStageVm> Store = WeakStore.Pin())
		{
			Store->GetChildren(Id, Out);
		}
		else
		{
			Out.Reset();
		}
	};
	GetRootIdFn = [WeakStore]()
	{
		const TSharedPtr<FTheatreUsdStageVm> Store = WeakStore.Pin();
		return Store.IsValid() ? Store->GetRoot() : TheatreVm::InvalidNodeId;
	};

	const TWeakPtr<FTheatreVmBinding> WeakBinding = LiveBinding;
	IsExpandedFn = [WeakBinding](TheatreVm::FNodeId Id)
	{
		const TSharedPtr<FTheatreVmBinding> Binding = WeakBinding.Pin();
		return Binding.IsValid() && Binding->IsExpanded(Id);
	};

	BatchHandle = InBinding->OnBatch().AddRaw(this, &FTheatreVmTreeBinder::HandleLiveBatch);
}

FTheatreVmTreeBinder::FTheatreVmTreeBinder(
	FGetChildrenFn InGetChildren,
	FGetRootIdFn InGetRootId,
	FIsExpandedFn InIsExpanded,
	FRequestRefreshFn InRequestRefresh,
	FSetItemExpansionFn InSetItemExpansion)
	: GetChildrenFn(MoveTemp(InGetChildren))
	, GetRootIdFn(MoveTemp(InGetRootId))
	, IsExpandedFn(MoveTemp(InIsExpanded))
	, RequestRefreshFn(MoveTemp(InRequestRefresh))
	, SetItemExpansionFn(MoveTemp(InSetItemExpansion))
{
}

FTheatreVmTreeBinder::~FTheatreVmTreeBinder()
{
	if (LiveBinding.IsValid())
	{
		// Immediate unsubscribe — mirrors FTheatreVmBinding's own teardown discipline (M5:
		// legal mid-broadcast, UE multicast delegates support removal during a broadcast).
		LiveBinding->OnBatch().Remove(BatchHandle);
	}
}

void FTheatreVmTreeBinder::ApplyBatch(const TheatreVm::FBatch& Batch)
{
	bool bStructural = false;
	for (const TheatreVm::FChange& Change : Batch.Changes)
	{
		switch (Change.Type)
		{
			case TheatreVm::EChangeType::StoreReset:
				ApplyStoreReset();
				bStructural = true;
				break;
			case TheatreVm::EChangeType::NodeAdded:
				ApplyAdd(Change);
				bStructural = true;
				break;
			case TheatreVm::EChangeType::NodeRemoved:
				ApplyRemove(Change);
				bStructural = true;
				break;
			case TheatreVm::EChangeType::NodeMoved:
				ApplyMove(Change);
				bStructural = true;
				break;
			case TheatreVm::EChangeType::ChildrenReordered:
				ApplyReorder(Change);
				bStructural = true;
				break;
			case TheatreVm::EChangeType::NodeRenamed:
			case TheatreVm::EChangeType::FieldsChanged:
			default:
				// Presentation-only — FTheatreVmTreeItem caches no name/path/field data (it is
				// read from the store at render time), so these have no structural effect here.
				break;
		}
	}

	// ONE refresh per batch, regardless of how many structural changes it carried — and none
	// at all for a purely presentational batch (rename/fields-only).
	if (bStructural && RequestRefreshFn)
	{
		RequestRefreshFn();
	}
}

TSharedPtr<FTheatreVmTreeItem> FTheatreVmTreeBinder::FindItem(TheatreVm::FNodeId Id) const
{
	if (const TSharedRef<FTheatreVmTreeItem>* Found = ItemsById.Find(Id))
	{
		return *Found;
	}
	return nullptr;
}

void FTheatreVmTreeBinder::GetChildrenOf(const TSharedPtr<FTheatreVmTreeItem>& Parent, TArray<TSharedPtr<FTheatreVmTreeItem>>& OutChildren) const
{
	OutChildren.Reset();
	if (Parent.IsValid())
	{
		OutChildren = Parent->CachedChildren;
	}
	else
	{
		OutChildren = RootItems;
	}
}

TArray<TSharedPtr<FTheatreVmTreeItem>>& FTheatreVmTreeBinder::ArrayFor(TheatreVm::FNodeId ParentId)
{
	const TheatreVm::FNodeId RootId = GetRootIdFn ? GetRootIdFn() : TheatreVm::InvalidNodeId;
	if (ParentId == RootId)
	{
		return RootItems;
	}
	if (const TSharedRef<FTheatreVmTreeItem>* Parent = ItemsById.Find(ParentId))
	{
		return (*Parent)->CachedChildren;
	}

	// Contract violation: NodeAdded/NodeMoved/ChildrenReordered's parent must already be
	// tracked — either the root or a parent added earlier in the SAME batch (ADR-03 rule 3,
	// "parent-before-child"). Loud, then degrade to RootItems rather than write through a
	// dangling reference.
	ensureAlwaysMsgf(false,
		TEXT("FTheatreVmTreeBinder: parent %llu is neither the root nor a tracked item — batch violates parent-before-child ordering"),
		ParentId);
	return RootItems;
}

TSharedRef<FTheatreVmTreeItem> FTheatreVmTreeBinder::GetOrCreateItem(TheatreVm::FNodeId Id, bool& bOutWasNew)
{
	if (const TSharedRef<FTheatreVmTreeItem>* Existing = ItemsById.Find(Id))
	{
		bOutWasNew = false;
		return *Existing;
	}
	bOutWasNew = true;
	const TSharedRef<FTheatreVmTreeItem> Item = MakeShared<FTheatreVmTreeItem>();
	Item->Id = Id;
	ItemsById.Add(Id, Item);
	return Item;
}

void FTheatreVmTreeBinder::RemoveSubtreeFromMap(const TSharedRef<FTheatreVmTreeItem>& Item)
{
	for (const TSharedPtr<FTheatreVmTreeItem>& Child : Item->CachedChildren)
	{
		if (Child.IsValid())
		{
			RemoveSubtreeFromMap(Child.ToSharedRef());
		}
	}
	ItemsById.Remove(Item->Id);
	ParentById.Remove(Item->Id);
}

void FTheatreVmTreeBinder::ApplyAdd(const TheatreVm::FChange& Change)
{
	bool bWasNew = false;
	const TSharedRef<FTheatreVmTreeItem> Item = GetOrCreateItem(Change.Node, bWasNew);

	TArray<TSharedPtr<FTheatreVmTreeItem>>& Siblings = ArrayFor(Change.NewParent);
	const int32 InsertIndex = FMath::Clamp(Change.IndexInParent, 0, Siblings.Num());
	Siblings.Insert(Item, InsertIndex);
	ParentById.Add(Change.Node, Change.NewParent);

	// Expansion-at-apply-time: no tick replay, IDs make it deterministic (ADR-06 §B).
	if (bWasNew && SetItemExpansionFn)
	{
		SetItemExpansionFn(Item, IsExpandedFn ? IsExpandedFn(Change.Node) : false);
	}
}

void FTheatreVmTreeBinder::ApplyRemove(const TheatreVm::FChange& Change)
{
	const TSharedRef<FTheatreVmTreeItem>* Found = ItemsById.Find(Change.Node);
	if (!Found)
	{
		return;	   // never tracked (binder created after this node existed) — nothing to do
	}
	const TSharedRef<FTheatreVmTreeItem> Item = *Found;

	if (const TheatreVm::FNodeId* ParentId = ParentById.Find(Change.Node))
	{
		TArray<TSharedPtr<FTheatreVmTreeItem>>& Siblings = ArrayFor(*ParentId);
		// Compared by FNodeId, not shared-pointer identity — unambiguous regardless of
		// TSharedPtr/TSharedRef mixed operator== support.
		Siblings.RemoveAll(
			[NodeId = Change.Node](const TSharedPtr<FTheatreVmTreeItem>& Candidate)
			{
				return Candidate.IsValid() && Candidate->Id == NodeId;
			});
	}

	// NodeRemoved is the subtree root; descendants are implied (no records for them) — drop
	// the whole cached subtree from the map so nothing leaks.
	RemoveSubtreeFromMap(Item);
}

void FTheatreVmTreeBinder::ApplyMove(const TheatreVm::FChange& Change)
{
	bool bWasNew = false;
	const TSharedRef<FTheatreVmTreeItem> Item = GetOrCreateItem(Change.Node, bWasNew);

	TArray<TSharedPtr<FTheatreVmTreeItem>>& OldSiblings = ArrayFor(Change.OldParent);
	// Compared by FNodeId — see ApplyRemove's identical rationale.
	OldSiblings.RemoveAll(
		[NodeId = Change.Node](const TSharedPtr<FTheatreVmTreeItem>& Candidate)
		{
			return Candidate.IsValid() && Candidate->Id == NodeId;
		});

	TArray<TSharedPtr<FTheatreVmTreeItem>>& NewSiblings = ArrayFor(Change.NewParent);
	const int32 InsertIndex = FMath::Clamp(Change.IndexInParent, 0, NewSiblings.Num());
	NewSiblings.Insert(Item, InsertIndex);
	ParentById.Add(Change.Node, Change.NewParent);

	if (bWasNew && SetItemExpansionFn)
	{
		// Defensive only — a NodeMoved node's identity survives (ADR-04), so it should
		// already be tracked; this mirrors ApplyAdd in case it somehow was not.
		SetItemExpansionFn(Item, IsExpandedFn ? IsExpandedFn(Change.Node) : false);
	}
}

void FTheatreVmTreeBinder::ApplyReorder(const TheatreVm::FChange& Change)
{
	if (!GetChildrenFn)
	{
		return;
	}
	TArray<TheatreVm::FNodeId> OrderedIds;
	GetChildrenFn(Change.Node, OrderedIds);

	TArray<TSharedPtr<FTheatreVmTreeItem>> NewOrder;
	NewOrder.Reserve(OrderedIds.Num());
	for (const TheatreVm::FNodeId ChildId : OrderedIds)
	{
		if (const TSharedRef<FTheatreVmTreeItem>* Child = ItemsById.Find(ChildId))
		{
			NewOrder.Add(*Child);
		}
		else
		{
			// Contract violation: a reorder can only involve children this binder already
			// tracks — genuinely new siblings arrive as NodeAdded earlier in the SAME batch
			// (ADR-03 rule 2 ordering).
			ensureAlwaysMsgf(false,
				TEXT("FTheatreVmTreeBinder: ChildrenReordered under %llu references untracked child %llu"),
				Change.Node, ChildId);
		}
	}
	ArrayFor(Change.Node) = MoveTemp(NewOrder);
}

TSharedRef<FTheatreVmTreeItem> FTheatreVmTreeBinder::RebuildSubtree(TheatreVm::FNodeId Id, TMap<TheatreVm::FNodeId, TSharedRef<FTheatreVmTreeItem>>& NewItems)
{
	// Reuses the OLD ItemsById entry when Id survived the reset (ADR-04 "matched IDs
	// survive") — the SAME TSharedRef, so STreeView's own expansion/selection sparse maps
	// (keyed by item identity) are untouched for survivors.
	bool bWasNew = false;
	const TSharedRef<FTheatreVmTreeItem> Item = GetOrCreateItem(Id, bWasNew);
	Item->CachedChildren.Reset();

	TArray<TheatreVm::FNodeId> Children;
	if (GetChildrenFn)
	{
		GetChildrenFn(Id, Children);
	}
	for (const TheatreVm::FNodeId ChildId : Children)
	{
		const TSharedRef<FTheatreVmTreeItem> ChildItem = RebuildSubtree(ChildId, NewItems);
		Item->CachedChildren.Add(ChildItem);
		ParentById.Add(ChildId, Id);
	}

	NewItems.Add(Id, Item);
	if (bWasNew && SetItemExpansionFn)
	{
		SetItemExpansionFn(Item, IsExpandedFn ? IsExpandedFn(Id) : false);
	}
	return Item;
}

void FTheatreVmTreeBinder::ApplyStoreReset()
{
	if (!GetChildrenFn || !GetRootIdFn)
	{
		ItemsById.Reset();
		ParentById.Reset();
		RootItems.Reset();
		return;
	}

	const TheatreVm::FNodeId RootId = GetRootIdFn();
	TMap<TheatreVm::FNodeId, TSharedRef<FTheatreVmTreeItem>> NewItems;

	TArray<TheatreVm::FNodeId> RootChildren;
	GetChildrenFn(RootId, RootChildren);

	RootItems.Reset();
	RootItems.Reserve(RootChildren.Num());
	for (const TheatreVm::FNodeId ChildId : RootChildren)
	{
		const TSharedRef<FTheatreVmTreeItem> Item = RebuildSubtree(ChildId, NewItems);
		RootItems.Add(Item);
		ParentById.Add(ChildId, RootId);
	}

	ItemsById = MoveTemp(NewItems);

	// Drop ParentById entries for anything that did not survive the reset.
	for (auto It = ParentById.CreateIterator(); It; ++It)
	{
		if (!ItemsById.Contains(It.Key()))
		{
			It.RemoveCurrent();
		}
	}
}
