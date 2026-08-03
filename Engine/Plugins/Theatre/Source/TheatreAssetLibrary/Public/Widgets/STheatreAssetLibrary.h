// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 28/10/2025

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "TheatreAssetDefinition.h"
#include "Widgets/SBoxPanel.h"


class SSearchBox;
class SAssetTileView;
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
	FReply RefreshAssetList();
	void OnAssetListUpdated();
	void AssetSelectionChanged(TSharedPtr<FTheatreAsset> Asset, ESelectInfo::Type SelectionType);
	TSharedRef<class ITableRow> MakeTileViewWidget(TSharedPtr<FTheatreAsset> Asset, const TSharedRef<class STableViewBase>& Table);
	TSharedPtr<SWidget> CreateContextMenuWidget();
	FReply OnDraggingAssetItem(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);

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

	// Index-aligned with Categories. Held so the category chips can be driven as one mutually
	// exclusive set - each chip only tracks its own toggle, so selecting one has to clear the rest.
	TArray<TSharedPtr<STheatreIconToggleButton>> CategoryChips;

	TSharedPtr<SAssetTileView> AssetTileView = nullptr;

	TArray<TSharedPtr<FTheatreAssetDefinition>> CurrentAssetViewSource;
	TArray<TSharedPtr<FTheatreAsset>> CurrentAssets;
	TArray<FText> Categories;

	FText CurrentCategory;
	bool bIsViewingProjectLibrary = true;
};
