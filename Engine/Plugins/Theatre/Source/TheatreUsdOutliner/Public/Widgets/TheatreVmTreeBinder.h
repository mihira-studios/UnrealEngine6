// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// FTheatreVmTreeBinder — the phase-1 tree binder (migration step 5). Applies VM batches
// (TheatreVm::FBatch) onto a TMap<FNodeId, TSharedRef<FTheatreVmTreeItem>> + a RootItems
// array so a generic STheatreUsdOutlinerTreeView<TSharedPtr<FTheatreVmTreeItem>> can render
// the store's tree. Contract source: .crew/design/02-architecture.md ADR-06 §B (as quoted
// to this step's implementer).
//
// "The phase-2 custom widget replaces the binder, not the store, not the binding: that is
// the swappability seam." No panel is wired to this binder yet (migration step 5 DoD) —
// TheatreEditor/TheatreTimeline are untouched by this step.
//
// Every store/widget touchpoint is INJECTED as a TFunction rather than taken as a concrete
// FTheatreUsdStageVm/STreeView dependency:
//   - FTheatreVmBinding's constructor is private (friend FTheatreUsdStageVm only), and the
//     store can only be brought to a readable "Live" state via production wiring (a real
//     stage actor) or FTheatreUsdStageSync::InstallForTest — a Private/ symbol of the
//     TheatreUsdOutlinerViewModels module, not reachable from this module's test file.
//   - STreeView<ItemType>::RootItems is a protected member of the generic tree-view
//     template (TheatreUsdOutlinerTreeView.h); a widget instance owns its own array and
//     nothing exists yet (no panel) to bind TreeItemsSource at this one array.
// Callback injection keeps FTheatreVmTreeBinder's core batch-application logic 100%
// testable with synthetic TheatreVm::FBatch objects and no live Slate/USD/store at all —
// the DoD's explicit ask ("factor the appliable logic so the map/expansion application is
// testable without a live widget").

#include "CoreMinimal.h"
#include "TheatreVmTypes.h"

class FTheatreVmBinding;

/**
 * Dumb tree-row identity wrapper. Deliberately holds NOTHING but structural identity —
 * name/path/icon/etc. are read at render time from the store (Store->FindNode(Id)), never
 * cached here. Giving STreeView a STABLE TSharedRef per FNodeId (never recreated across
 * batches for the same live ID) is what lets its own internal expansion/selection sparse
 * maps (keyed by ItemType) survive reconciles — the exact same "identity survives" contract
 * FTheatreVmBinding's expansion state relies on.
 */
struct FTheatreVmTreeItem
{
	TheatreVm::FNodeId Id = TheatreVm::InvalidNodeId;
	TArray<TSharedPtr<FTheatreVmTreeItem>> CachedChildren;
};

class THEATREUSDOUTLINER_API FTheatreVmTreeBinder
{
public:
	using FGetChildrenFn = TFunction<void(TheatreVm::FNodeId, TArray<TheatreVm::FNodeId>&)>;
	using FGetRootIdFn = TFunction<TheatreVm::FNodeId()>;
	using FIsExpandedFn = TFunction<bool(TheatreVm::FNodeId)>;
	using FRequestRefreshFn = TFunction<void()>;
	using FSetItemExpansionFn = TFunction<void(const TSharedRef<FTheatreVmTreeItem>&, bool)>;

	/**
	 * Production constructor. GetChildren/GetRootId/IsExpanded are derived from InBinding's
	 * store; RequestRefresh/SetItemExpansion are the only widget-facing hooks a real panel
	 * needs to supply (a later step — "no panel wired yet" per this step's DoD). Subscribes
	 * to InBinding->OnBatch() for the binder's lifetime; unsubscribes in the destructor.
	 */
	explicit FTheatreVmTreeBinder(
		TSharedRef<FTheatreVmBinding> InBinding,
		FRequestRefreshFn InRequestRefresh = nullptr,
		FSetItemExpansionFn InSetItemExpansion = nullptr);

	/**
	 * Fully-injected constructor — the unit-test seam. No live binding, no delegate
	 * subscription; drive ApplyBatch() directly with synthetic batches.
	 */
	FTheatreVmTreeBinder(
		FGetChildrenFn InGetChildren,
		FGetRootIdFn InGetRootId,
		FIsExpandedFn InIsExpanded,
		FRequestRefreshFn InRequestRefresh = nullptr,
		FSetItemExpansionFn InSetItemExpansion = nullptr);

	~FTheatreVmTreeBinder();

	FTheatreVmTreeBinder(const FTheatreVmTreeBinder&) = delete;
	FTheatreVmTreeBinder& operator=(const FTheatreVmTreeBinder&) = delete;

	/**
	 * Applies one VM batch: adds/removes/moves/reorders mutate the item map + RootItems,
	 * StoreReset rebuilds wholesale (survivor IDs reuse their existing FTheatreVmTreeItem so
	 * STreeView's own expansion/selection state on them is untouched), then AT MOST ONE
	 * RequestRefresh fires for the whole batch. NodeRenamed/FieldsChanged are no-ops here —
	 * they touch presentation, not structure, and this binder caches no presentation data.
	 * Newly-created items get SetItemExpansion applied immediately, from the binding's
	 * current IsExpanded state, at apply time — no tick replay, IDs make it deterministic.
	 */
	void ApplyBatch(const TheatreVm::FBatch& Batch);

	const TArray<TSharedPtr<FTheatreVmTreeItem>>& GetRootItems() const { return RootItems; }
	TSharedPtr<FTheatreVmTreeItem> FindItem(TheatreVm::FNodeId Id) const;

	/** OnGetChildren-shaped accessor for a real STheatreUsdOutlinerTreeView<T> to bind to. */
	void GetChildrenOf(const TSharedPtr<FTheatreVmTreeItem>& Parent, TArray<TSharedPtr<FTheatreVmTreeItem>>& OutChildren) const;

private:
	void HandleLiveBatch(const TheatreVm::FBatch& Batch) { ApplyBatch(Batch); }

	TArray<TSharedPtr<FTheatreVmTreeItem>>& ArrayFor(TheatreVm::FNodeId ParentId);
	TSharedRef<FTheatreVmTreeItem> GetOrCreateItem(TheatreVm::FNodeId Id, bool& bOutWasNew);
	void RemoveSubtreeFromMap(const TSharedRef<FTheatreVmTreeItem>& Item);

	void ApplyAdd(const TheatreVm::FChange& Change);
	void ApplyRemove(const TheatreVm::FChange& Change);
	void ApplyMove(const TheatreVm::FChange& Change);
	void ApplyReorder(const TheatreVm::FChange& Change);
	void ApplyStoreReset();
	TSharedRef<FTheatreVmTreeItem> RebuildSubtree(TheatreVm::FNodeId Id, TMap<TheatreVm::FNodeId, TSharedRef<FTheatreVmTreeItem>>& NewItems);

	FGetChildrenFn GetChildrenFn;
	FGetRootIdFn GetRootIdFn;
	FIsExpandedFn IsExpandedFn;
	FRequestRefreshFn RequestRefreshFn;
	FSetItemExpansionFn SetItemExpansionFn;

	TMap<TheatreVm::FNodeId, TSharedRef<FTheatreVmTreeItem>> ItemsById;
	TMap<TheatreVm::FNodeId, TheatreVm::FNodeId> ParentById;
	TArray<TSharedPtr<FTheatreVmTreeItem>> RootItems;

	// Kept alive only when the live-binding constructor was used, so its OnBatch() delegate
	// (which BatchHandle is registered against) outlives us.
	TSharedPtr<FTheatreVmBinding> LiveBinding;
	FDelegateHandle BatchHandle;
};
