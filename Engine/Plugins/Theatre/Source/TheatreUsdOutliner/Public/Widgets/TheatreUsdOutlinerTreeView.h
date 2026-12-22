// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SWidget.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/STreeView.h"

class ITheatreUsdTreeViewItem;


class FTheatreUsdTreeViewColumn
{
public:
	virtual ~FTheatreUsdTreeViewColumn() = default;

	virtual TSharedRef<SWidget> GenerateWidget(const TSharedPtr<ITheatreUsdTreeViewItem> TreeItem, const TSharedPtr<ITableRow> TableRow) = 0;

public:
	bool bIsMainColumn = false;
};


struct FTheatreSharedUsdTreeData
{
	TMap<FName, TSharedRef<FTheatreUsdTreeViewColumn>> Columns;
};

/**
 * 
 */
template<typename ItemType>
class /*THEATREUSDOUTLINER_API*/ STheatreUsdOutlinerTreeView : public STreeView<ItemType>
{
public:
	SLATE_BEGIN_ARGS(STheatreUsdOutlinerTreeView)
	{			
	}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	void AddColumn(
		FName ColumnKey,
		FText ColumnLabel,
		TSharedRef<FTheatreUsdTreeViewColumn> Column,
		SHeaderRow::FColumn::FArguments ColumnArgs = SHeaderRow::FColumn::FArguments()
		);
	virtual void SetupColumns() = 0;

	virtual TSharedRef<ITableRow> OnGenerateRow(ItemType InDisplayNode, const TSharedRef<STableViewBase>& OwnerTable) = 0;
	virtual void OnGetChildren(ItemType InParent, TArray<ItemType>& OutChildren) const = 0;

	virtual void OnTreeItemScrolledIntoView(ItemType TreeItem, const TSharedPtr<ITableRow>& Widget)
	{}

protected:
	TSharedPtr<SHeaderRow> HeaderRowWidget;
	TArray<ItemType> RootItems;

	TSharedPtr<FTheatreSharedUsdTreeData> SharedData;
};


template <typename ItemType>
inline void STheatreUsdOutlinerTreeView<ItemType>::AddColumn(
	FName ColumnKey,
	FText ColumnLabel,
	TSharedRef<FTheatreUsdTreeViewColumn> Column,
	SHeaderRow::FColumn::FArguments ColumnArgs)
{
	ColumnArgs.ColumnId(ColumnKey);
	ColumnArgs.DefaultLabel(ColumnLabel);

	HeaderRowWidget->AddColumn(ColumnArgs);
	SharedData->Columns.Add(ColumnKey, MoveTemp(Column));
}


template<typename ItemType>
inline void STheatreUsdOutlinerTreeView<ItemType>::Construct(const FArguments& InArgs)
{
	SharedData = MakeShared<FTheatreSharedUsdTreeData>();
	HeaderRowWidget = SNew(SHeaderRow).Visibility(EVisibility::Visible);
	SetupColumns();

	STreeView<ItemType>::Construct(typename STreeView<ItemType>::FArguments()
										.TreeItemsSource(&RootItems)
										.OnGenerateRow(this, &STheatreUsdOutlinerTreeView<ItemType>::OnGenerateRow)
										.OnGetChildren(this, &STheatreUsdOutlinerTreeView<ItemType>::OnGetChildren)
										.OnItemScrolledIntoView(this, &STheatreUsdOutlinerTreeView<ItemType>::OnTreeItemScrolledIntoView)
										.HeaderRow(HeaderRowWidget));
}

// STheatreUsdTreeRow<ItemType> (the cast-dispatch row that resolved ColumnName via
// SharedData->Columns and cast the tree item to ITheatreUsdTreeViewItem) was deleted at
// migration step 8: zero instantiations remained anywhere in the plugin — the live consumer
// (STheatreUsdStageTreeView, TheatreEditor) uses its own bespoke FTheatreVmStageTreeRow instead
// (see TheatreUsdStageTreeView.cpp/.h). FTheatreUsdTreeViewColumn and FTheatreSharedUsdTreeData
// above are kept regardless: STheatreUsdOutlinerTreeView<ItemType>::AddColumn still declares a
// TSharedRef<FTheatreUsdTreeViewColumn> parameter, and ::Construct still allocates a
// FTheatreSharedUsdTreeData into the (still-used) SharedData member — see .crew/MIGRATION-STATE.md
// step 8 for the full record.
