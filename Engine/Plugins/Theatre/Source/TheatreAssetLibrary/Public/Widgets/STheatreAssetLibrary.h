// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 28/10/2025

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "TheatreAssetDefinition.h"
#include "Widgets/SBoxPanel.h"


class SFilterSearchBox;
class SAssetTileView;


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

	// Dismisses the Asset Library status-bar drawer this widget lives in. The drawer ID
	// ("MvlTheatrePanel") is hardcoded rather than referencing
	// FTheatreEditorModule::TheatreAssetLibraryDrawerId to avoid a TheatreAssetLibrary ->
	// TheatreEditor module dependency (TheatreEditor already depends on TheatreAssetLibrary,
	// so the reverse would be circular). See Docs/UI_System_Decisions.md § In Progress.
	FReply OnHideClicked();

protected:

	TSharedPtr<SHorizontalBox> CategoriesPanel = nullptr;
	TSharedPtr<SFilterSearchBox> SearchBox = nullptr;

	TSharedPtr<SAssetTileView> AssetTileView = nullptr;

	TArray<TSharedPtr<FTheatreAssetDefinition>> CurrentAssetViewSource;
	TArray<TSharedPtr<FTheatreAsset>> CurrentAssets;
	TArray<FText> Categories;

	FText CurrentCategory;
	bool bIsViewingProjectLibrary = true;
};
