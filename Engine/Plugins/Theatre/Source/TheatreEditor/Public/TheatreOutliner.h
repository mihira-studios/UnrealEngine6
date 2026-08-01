// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "TheatreUsdStageVm.h"
#include "TheatreVmTypes.h"
#include "GameFramework/Actor.h"
#include "Widgets/SCompoundWidget.h"

class AUsdStageActor;

namespace UE
{
	class FUsdPrim;
	class FSdfPath;
}

// Delegate signature: fires whenever the Theatre outliner's actor selection changes.
// Passes the full set of currently selected actors (empty set = nothing selected).
DECLARE_MULTICAST_DELEGATE_OneParam(FOnTheatreSelectionChanged, const TSet<AActor*>& /*NewSelection*/);

#if USE_USD_SDK
/**
 *
 */
class THEATREEDITOR_API STheatreOutliner : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreOutliner)
		{
		}

	SLATE_END_ARGS()

	virtual ~STheatreOutliner() override;

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs);

	// Attaches to a new stage actor
	void AttachToStageActor(AUsdStageActor* InUsdStageActor);
	AUsdStageActor* GetStageActor() const;

	/**
	 * The VM store backing this outliner, or null before it is attached. Exposed so module-level
	 * shortcuts (Ctrl+D duplicate) can drive Store->Request* ops - the MVVM structural-edit path - and
	 * read the store's selection, which BOTH the tree and the viewport feed.
	 */
	TSharedPtr<FTheatreUsdStageVm> GetStore() const { return Store; }

	TArray<UE::FUsdPrim> GetSelectedPrims() const;
	void SetSelectedPrims(const TArray<UE::FUsdPrim>& NewSelection) const;

	FString GetSelectedPrimPath() const { return SelectedPrimPath; }

	// Count of immediate children of the six category folders — UNFILTERED (step-6 recorded
	// deviation: the legacy Xformable schema-inheritance filter is inexpressible on
	// FNodeSnapshot's exact TypeName; ticketed as a possible bIsXformable snapshot bit). Can
	// overcount by non-transform prims placed directly in a category folder. Cached; recomputed
	// on structural VM batches (HandleStoreBatch), not every Slate tick. Backs the Outliner
	// header's object-count subtitle.
	int32 GetPrimCount() const { return CachedPrimCount; }

	TSet<AActor*> GetCurrentlySelectedActors() const { return CurrentlySelectedActors; }

	// ------------------------------------------------------------------
	// Broadcast whenever CurrentlySelectedActors changes.
	// Bind to this from TheatreEditor to drive the Details Panel.
	// ------------------------------------------------------------------
	FOnTheatreSelectionChanged OnTheatreSelectionChanged;

protected:
	/**
	 * Collapses the Outliner chip-dock panel (this card plus the Details panel it shares that panel
	 * with) via the ITheatreViewportService bus. Bound to the header's "Hide" button.
	 *
	 * While collapsed the only way back is the bottom-left "Outliner (O)" restore button mounted by
	 * FTheatreEditorModule, or the O key - this panel's own chip lives on the left strip, which is not
	 * built. The panel Id is hardcoded to match MakeOutliner's descriptor in TheatreEditor.cpp.
	 */
	FReply OnHideClicked();

	void SetupStageActorDelegates();
	void ClearStageActorDelegates();

	void OnViewportSelectionChanged(UObject* NewSelection);

	/**
	 * Redirect a viewport selection of a skeletal-mesh ACTOR onto its immediate parent actor, when that
	 * parent was generated from a USD prim. Returns true if it changed the editor selection.
	 *
	 * AUsdStageActor spawns a separate skeletal-mesh actor parented under the asset's generated actor;
	 * only the parent is bound to the USD prim path, so a raw click selects a child whose gizmo moves
	 * nothing in USD. See the implementation comment.
	 */
	bool RedirectSkeletalMeshActorSelection();

	// Store-level selection channel (ADR-06 §D): fires for every FTheatreUsdStageVm::SetSelection
	// call, from any consumer. ViewportSync is THIS panel's own outbound tag (see
	// OnViewportSelectionChanged) — a notification carrying it is our own echo, so it is not
	// pushed back into the viewport; every other source (User from the tree, Programmatic,
	// StorePrune) is.
	void HandleStoreSelectionChanged(const TArray<TheatreVm::FNodeId>& Ids, ESelectionSource Source);

	// Recomputed whenever a structural VM batch (add/remove/move/reset) arrives.
	void HandleStoreBatch(const TheatreVm::FBatch& Batch);

	// Walks the store's tree from its root via GetChildren, four levels deep, with NO
	// materialization holds. Correct today ONLY because the store materializes eagerly
	// (step-5 recorded deviation). LAZINESS-PHASE PREREQUISITE (step-7 review F5): when
	// AddSubtree starts gating on the hold union, this walk silently undercounts collapsed
	// categories toward zero — it must switch to a store-side count API or acquire holds on
	// the category folders first.
	int32 ComputePrimCount() const;

	AUsdStageActor* GetStageActorOrCDO() const;

protected:
	TSharedPtr<class STheatreUsdStageTreeView> UsdStageTreeView;

	TSharedPtr<FTheatreUsdStageVm> Store;
	FDelegateHandle StoreBatchHandle;
	FDelegateHandle StoreSelectionHandle;

	FDelegateHandle OnActorLoadedHandle;
	FDelegateHandle OnActorDestroyedHandle;
	FDelegateHandle OnViewportSelectionChangedHandle;

	FString SelectedPrimPath;

	TSet<AActor*> CurrentlySelectedActors;

	int32 CachedPrimCount = 0;

	// Re-entrancy guard against GEditor's OWN synchronous self-notify: GEditor->SelectActor/
	// SelectComponent (inside HandleStoreSelectionChanged) fires USelection::SelectionChangedEvent
	// synchronously, re-entering OnViewportSelectionChanged on the same call stack. That hazard
	// is orthogonal to the VM's selection channel (USelection carries no provenance at all, and
	// letting the reentrant call reach Store->SetSelection here would trip the VM's own
	// "mutation from inside a broadcast" reentrancy trap, ADR-03 M1, on an ordinary tree click —
	// engine/VM-source-verified, see the migration step 6 report). This one bool is scoped to
	// exactly that call; it is NOT a VM-selection-channel guard (that role is fully replaced by
	// ESelectionSource provenance — see HandleStoreSelectionChanged) and it is not the old
	// bUpdatingPrimSelection (superseded by provenance too).
	bool bIsPushingSelectionToViewport = false;

	/**
	 * Recursion guard for RedirectSkeletalMeshActorSelection: its SelectActor calls re-fire
	 * USelection::SelectionChangedEvent synchronously, re-entering OnViewportSelectionChanged on the same
	 * stack. The second pass has nothing left to redirect, but this makes termination explicit rather
	 * than relying on that.
	 */
	bool bRedirectingSkeletalSelection = false;

	FDelegateHandle OnEditorCloseHandle;

private:
	AUsdStageActor* UsdStageActor = nullptr;
};

#endif
