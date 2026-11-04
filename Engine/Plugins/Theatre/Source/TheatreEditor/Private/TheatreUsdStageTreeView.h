// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "TheatreUsdStageVm.h"
#include "TheatreVmBinding.h"
#include "TheatreVmTypes.h"
#include "UsdWrappers/UsdPrim.h"
#include "Widgets/TheatreUsdOutlinerTreeView.h"
#include "Widgets/TheatreVmTreeBinder.h"

class FUICommandList;

namespace UE::TheatreOutlinerColumns
{
	// Fixed widths for the trailing per-row columns, shared with the Outliner sub-header's
	// "V"/"P" column-header labels (TheatreOutliner.cpp) so they all line up vertically
	// regardless of a given row's content. Layout per row is [Eye][Count spacer][Payload]:
	// the eye sits under "V"; under "P" is either the payload checkbox (prim rows) or the
	// child count (category folders), which are mutually exclusive. The Count column is an
	// empty spacer reproducing the gap between the "V" and "P" labels. Eye/Payload match
	// Theatre.Outliner.ListItemHeight (the fixed-size box MakeVisibilityWidget wraps its
	// icon/button in); the spacer is narrower.
	constexpr float CountColumnWidth = 14.f;
	constexpr float EyeColumnWidth = 20.f;
	constexpr float PayloadColumnWidth = 20.f;
	// Colour-tag chip (ADR 65), leading the trailing columns: [Tag][Eye][Count spacer][Payload].
	// Rows that cannot carry a tag (anything but a chr/prp/env slot) keep an empty cell of this
	// width so the eye column still lines up under "V".
	constexpr float TagColumnWidth = 44.f;
}

#if USE_USD_SDK

/**
 * VM-backed stage outliner tree (migration step 6, ADR-06 §B/§D). This widget is Slate
 * composition and column widgets ONLY: structure comes from FTheatreUsdStageVm via a
 * FTheatreVmBinding + FTheatreVmTreeBinder, and selection comes from the store's shared
 * selection channel (FTheatreUsdStageVm::OnSelectionChanged/SetSelection). It owns no USD
 * state, no locks, no stage-actor delegates, and no pxr includes — the VM store's sync
 * engine (TheatreUsdOutlinerViewModels, Private/) is the sole listener translating USD
 * notices into batches; this widget only ever reads FNodeSnapshot by FNodeId.
 */
class STheatreUsdStageTreeView : public STheatreUsdOutlinerTreeView<TSharedPtr<FTheatreVmTreeItem>>
{
public:
	SLATE_BEGIN_ARGS(STheatreUsdStageTreeView)
	{
	}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreUsdStageTreeView() override;

	// FString-based: prim<->UE::FUsdPrim conversion (needed only for the public
	// STheatreOutliner::GetSelectedPrims/SetSelectedPrims surface) lives in TheatreOutliner.cpp,
	// which already owns the AUsdStageActor/UsdWrappers dependency for viewport-selection sync.
	void SetSelectedPrimPaths(const TArray<FString>& PrimPaths);
	TArray<FString> GetSelectedPrimPaths() const;

private:
	virtual TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FTheatreVmTreeItem> InDisplayNode, const TSharedRef<STableViewBase>& OwnerTable) override;
	virtual void OnGetChildren(TSharedPtr<FTheatreVmTreeItem> InParent, TArray<TSharedPtr<FTheatreVmTreeItem>>& OutChildren) const override;

	virtual bool SupportsKeyboardFocus() const override
	{
		return true;
	}
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

	// --- UICommandList actions (Ctrl+D, F) -------------------------------------------------------
	// Bound in Construct. See the MapAction block there for why F must be bound on THIS widget rather
	// than relying on SEditorViewport's own binding.

	/** F: frame the store's current selection in the viewport, through the viewport-service bus. */
	void OnFocusSelectionInViewport();

	/** Gate for both of the above: something is actually selected. */
	bool HasSelection() const;

	void ScrollItemIntoView(const TSharedPtr<FTheatreVmTreeItem>& TreeItem);
	virtual void OnTreeItemScrolledIntoView(TSharedPtr<FTheatreVmTreeItem> TreeItem, const TSharedPtr<ITableRow>& Widget) override;

	/**
	 * One-shot active-timer body for the deferred reveal (step-7 review F2): store selection
	 * notifications broadcast under bBroadcasting, and revealing a prim expands its collapsed
	 * ancestors — a binding write that must not happen mid-broadcast. Resolves by ID at fire
	 * time (the item may have been replaced/removed by an intervening batch).
	 */
	EActiveTimerReturnType RevealDeferred(double InCurrentTime, float InDeltaTime, TheatreVm::FNodeId RevealId);

	virtual void SetupColumns() override;

	void OnAddChildPrim();
	bool CanAddChildPrim() const;

	// Native Slate callbacks (STreeView<ItemType>::OnSelectionChanged/OnExpansionChanged).
	void HandleSelectionChanged(TSharedPtr<FTheatreVmTreeItem> Item, ESelectInfo::Type SelectionType);
	void HandleExpansionChanged(TSharedPtr<FTheatreVmTreeItem> Item, bool bExpanded);

	// Store-level selection channel (ADR-06 §D): fires for every FTheatreUsdStageVm::SetSelection
	// call, from any consumer. User is THIS widget's own outbound tag (see HandleSelectionChanged)
	// — a notification carrying it is our own echo, so it's ignored here; every other source
	// (ViewportSync, Programmatic, StorePrune) updates the Slate selection to match.
	void HandleStoreSelectionChanged(const TArray<TheatreVm::FNodeId>& Ids, ESelectionSource Source);

	TSharedPtr<FTheatreUsdStageVm> GetStore() const;

	TSharedPtr<FTheatreVmBinding> Binding;
	TUniquePtr<FTheatreVmTreeBinder> TreeBinder;
	FDelegateHandle StoreSelectionHandle;

	TSharedPtr<FUICommandList> UICommandList;

	// Re-entrancy guard against Slate's OWN synchronous self-notify: STreeView::SetItemSelection
	// calls OnSelectionChanged synchronously (Private_SignalSelectionChanged, engine-verified —
	// see the migration step 6 report), so applying a store-driven selection via SetItemSelection
	// would otherwise immediately re-enter HandleSelectionChanged and mislabel the echo as a
	// fresh user click. Scoped to exactly that call; NOT one of the VM-selection-channel guards
	// (those are replaced by ESelectionSource provenance, see HandleStoreSelectionChanged).
	bool bApplyingStoreSelection = false;

	// True while the binder is applying a VM batch to this widget (step-7 review F1). STreeView's
	// Private_SetItemExpansion fires OnExpansionChanged synchronously whenever expansion state
	// actually changes, so the binder's own SetItemExpansion calls (default-expand, restore)
	// would otherwise echo into Binding->SetExpanded — a store mutation from inside the OnBatch
	// broadcast (ensureAlways trap, ADR-03 M1). With this guard, only genuine user toggles and
	// the deferred reveal (RevealDeferred, outside any broadcast) reach the binding.
	bool bApplyingVmBatch = false;
};

#endif
