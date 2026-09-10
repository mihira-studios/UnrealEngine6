// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 28/10/2025

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "TheatreAssetDefinition.h"
#include "Widgets/SBoxPanel.h"


class SSearchBox;
class SAssetTileView;
class SEditableTextBox;
class STheatreIconToggleButton;


/*
 *Asset library widget is similar to the content browser. It presents Theatre assets in a Tile view and supports filtering by category
 */
class THEATREASSETLIBRARY_API STheatreAssetLibrary : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreAssetLibrary)
		{
		}
	SLATE_END_ARGS()

	~STheatreAssetLibrary();

	void Construct(const FArguments& Args);
	
	TSharedRef<SAssetTileView> CreateAssetTileView();
	void BuildCategoryMenu();
	void SetViewCategory(const FText& Category, bool bIsProjectLibrary = true);

	FReply OnCategorySelected(FText Category);
	FReply OnClickedAssetScopeButton(bool bIsProjectScope);

	/**
	 * The category to open for the CURRENT scope, used by every caller that needs a sensible landing
	 * category (initial Construct, a scope flip, a catalog refresh).
	 *
	 * Scope-aware because the two scopes have opposite shapes. The project library is a set of
	 * catalog categories with chips to pick between them, so the default is "whatever was already
	 * selected if it still exists, else the first one". The blockout scope has exactly one category -
	 * FTheatreBlockoutKit::CategoryName() - and no chips, so its default is that constant, always.
	 *
	 * This is NOT cosmetic: MakeTileViewWidget early-returns an EMPTY table row whenever
	 * Asset->Category != CurrentCategory. Landing on an empty CurrentCategory in blockout scope
	 * renders a shelf of blank tiles rather than an error, which is exactly the failure the three
	 * open-coded copies of this ternary used to be one edit away from.
	 */
	FText DefaultCategoryForScope(bool bIsProjectScope) const;
	FReply RefreshAssetList();
	void OnAssetListUpdated();
	void AssetSelectionChanged(TSharedPtr<FTheatreAsset> Asset, ESelectInfo::Type SelectionType);
	TSharedRef<class ITableRow> MakeTileViewWidget(TSharedPtr<FTheatreAsset> Asset, const TSharedRef<class STableViewBase>& Table);
	TSharedPtr<SWidget> CreateContextMenuWidget();
	FReply OnDraggingAssetItem(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);

	/**
	 * The blockout tag currently typed into the panel's tag field, trimmed. Single accessor so the
	 * capture point has exactly one thing to read. Empty is a legitimate state - the refusal lives
	 * at the drop, not here.
	 */
	FString GetCurrentBlockoutTag() const;

protected:

	void ClearTextureResources();
	void OnSearchKeywordCommitted(const FText&, ETextCommit::Type);

	// Collapses the chip-dock drawer panel this widget is registered as, via the
	// ITheatreViewportService bus. Bound to the header's "Hide" button, which is the only
	// pointer-driven way back to the collapsed state while the panel is open (its drawer tab is
	// hidden then - see FTheatreDockPanelDesc::bHideChipWhenOpen). The panel Id is hardcoded rather
	// than referencing FTheatreEditorModule's descriptor to avoid a TheatreAssetLibrary ->
	// TheatreEditor module dependency (TheatreEditor already depends on TheatreAssetLibrary, so the
	// reverse would be circular).
	FReply OnHideClicked();

protected:

	TSharedPtr<SHorizontalBox> CategoriesPanel = nullptr;
	TSharedPtr<SSearchBox> SearchBox = nullptr;

	/**
	 * Blockout tag field, beside the search box. Prims placed from the blockout kit are named
	 * <tag>_1, <tag>_2, ... at birth and are NEVER renamed, so the tag has to be known BEFORE the
	 * drop completes. A panel-side field is the mechanism precisely because it raises nothing during
	 * the drag - asking at drop time would mean a dialog while the drag still owns mouse capture,
	 * which is the known Win32/Slate stuck-capture hazard.
	 *
	 * Only visible in the blockout scope: it names nothing when the shelf is showing published
	 * catalog assets, and a live-looking field that silently does nothing is worse than an absent
	 * one. It is COLLAPSED rather than hidden so it surrenders its width to the search box in the
	 * project scope. The widget still exists in both scopes, so GetCurrentBlockoutTag() keeps
	 * working without a validity dance - and whatever was typed survives a round trip through the
	 * project scope.
	 */
	TSharedPtr<SEditableTextBox> BlockoutTagBox = nullptr;

	// Index-aligned with Categories. Held so the category chips can be driven as one mutually
	// exclusive set - each chip only tracks its own toggle, so selecting one has to clear the rest.
	TArray<TSharedPtr<STheatreIconToggleButton>> CategoryChips;

	TSharedPtr<SAssetTileView> AssetTileView = nullptr;

	TArray<TSharedPtr<FTheatreAssetDefinition>> CurrentAssetViewSource;
	TArray<TSharedPtr<FTheatreAsset>> CurrentAssets;
	TArray<FText> Categories;

	FText CurrentCategory;

	/**
	 * Which of the header switch's two scopes is showing: true = the project's published catalog,
	 * false = the plugin-local Blockout Primitives kit.
	 *
	 * The switch used to offer "Global Assets", which never did anything - GlobalAssetList was
	 * emptied on Deinitialize and never filled, and global assets have since been dropped as a
	 * concept. The right-hand segment now selects the blockout kit, which previously appeared as a
	 * "dprims" chip mixed in among the catalog's real categories.
	 */
	bool bIsViewingProjectLibrary = true;
};
