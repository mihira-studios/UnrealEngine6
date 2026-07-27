// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "TheatreUsdPrimViewModel.h"
#include "UsdWrappers/UsdStage.h"
#include "Widgets/TheatreUsdOutlinerTreeView.h"


class AUsdStageActor;
class FUICommandList;
enum class EPayloadsTrigger;
// For Later
//enum class EUsdDuplicateType : uint8;

namespace UE
{
	class FUsdPrim;
}

namespace UsdUtils
{
	enum class ECollapsingPreference : uint8;
}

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
}

#if USE_USD_SDK

DECLARE_DELEGATE_OneParam(FOnPrimSelectionChanged, const TArray<FString>& /* NewSelection */)
DECLARE_DELEGATE_OneParam(FOnAddPrim, FString)

/**
 * 
 */
class STheatreUsdStageTreeView : public STheatreUsdOutlinerTreeView<FTheatreUsdPrimViewModelRef>
{
public:
	SLATE_BEGIN_ARGS(STheatreUsdStageTreeView)
	{		
	}
	SLATE_EVENT(FOnPrimSelectionChanged, OnPrimSelectionChanged)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreUsdStageTreeView() override;

	void Refresh(const UE::FUsdStageWeak& NewStage);
	void RefreshPrim(const FString& PrimPath, bool bResync);

	FTheatreUsdPrimViewModelPtr GetItemFromPrimPath(const FString& PrimPath);

	void SetSelectedPrimPaths(const TArray<FString>& PrimPaths);
	void SetSelectedPrims(const TArray<UE::FUsdPrim>& Prims);
	TArray<FString> GetSelectedPrimPaths();
	TArray<UE::FUsdPrim> GetSelectedPrims();

private:
	virtual TSharedRef<ITableRow> OnGenerateRow(FTheatreUsdPrimViewModelRef InDisplayNode, const TSharedRef<STableViewBase>& OwnerTable) override;
	virtual void OnGetChildren(FTheatreUsdPrimViewModelRef InParent, TArray<FTheatreUsdPrimViewModelRef>& OutChildren) const override;

	virtual bool SupportsKeyboardFocus() const override
	{
		return true;
	}
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

	void ScrollItemIntoView(FTheatreUsdPrimViewModelRef TreeItem);
	virtual void OnTreeItemScrolledIntoView(FTheatreUsdPrimViewModelRef TreeItem, const TSharedPtr<ITableRow>& Widget) override;

	// For later
	//void OnPrimNameCommitted(const FTheatreUsdPrimViewModelRef& TreeItem, const FText& InPrimName);
	//void OnPrimNameUpdated(const FTheatreUsdPrimViewModelRef& TreeItem, const FText& InPrimName, FText& ErrorMessage);

	virtual void SetupColumns() override;

	// For later
	//TSharedPtr<SWidget> ConstructPrimContextMenu();
	//
	//void OnToggleAllPayloads(EPayloadsTrigger PayloadsTrigger);
	//
	//void FillDuplicateSubmenu(FMenuBuilder& MenuBuilder);
	//void FillCollapsingSubmenu(FMenuBuilder& MenuBuilder);
	//void FillAddSchemaSubmenu(FMenuBuilder& MenuBuilder);
	//void FillRemoveSchemaSubmenu(FMenuBuilder& MenuBuilder);

	void OnAddChildPrim();
	// For later
	//void OnDuplicatePrim(EUsdDuplicateType DuplicateType);
	//void OnDeletePrim();
	void OnSetCollapsingPreference(UsdUtils::ECollapsingPreference Preference);

	// For later
	//void OnAddPayload();
	//void OnClearPayloads();

	bool CanAddChildPrim() const;
	bool DoesPrimExistOnStage() const;
	bool DoesPrimExistOnTarget() const;
	bool DoesPrimHaveSpecOnLocalLayerStack() const;
	bool DoesPrimHavePayloadOnLocalLayerStack() const;
	bool DoSelectedPrimsHaveCollapsingPreference(UsdUtils::ECollapsingPreference Preference) const;

	void RequestExpansionStateRestore();
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	void SelectItemsInternal(const TArray<FTheatreUsdPrimViewModelRef>& ItemsToSelect);

public:
	// Update only on Slate tick, but can receive a USD notice at any point, from any thread.
	// These vars are used to control what gets updated on the next tick
	FString PrimPathToSelect;
	bool bNeedsFullUpdate = false;

	// Append requests to refresh prims on the stage tree view to the end of this array as they arrive
	// and then perform them all at once on SlateTick.
	// Elements map from prim path to whether the update needs to be a resync or not.
	TArray<TPair<FString, bool>> PrimsToRefresh;

	// Use a lock because some of the notices that will update these refresh vars can be sent from TBB threads.
	// FCriticalSection (not FRWLock): every critical section on this state mutates it (Emplace/Reset/Swap/
	// flag writes) — there are no read-only accesses, so a read-write lock misstated the access pattern.
	mutable FCriticalSection RefreshStateLock;

private:
	// should always be valid, we keep the one we're given on Refresh()
	UE::FUsdStageWeak UsdStage;

	// store across refreshes
	TSet<FString> ExpandedPrimPaths;
	TOptional<bool> RootWasExpanded;
	bool bNeedExpansionStateRefresh = false;

	FOnPrimSelectionChanged OnPrimSelectionChanged;

	FDelegateHandle PostUndoRedoHandle;

	TSharedPtr<FUICommandList> UICommandList;
};

#endif