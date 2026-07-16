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

template<typename ItemType>
class STheatreUsdTreeRow : public SMultiColumnTableRow<ItemType>
{
public:
	typedef typename STableRow<ItemType>::FOnCanAcceptDrop FTheatreUsdOnCanAcceptDrop;
	typedef typename STableRow<ItemType>::FOnAcceptDrop FTheatreUsdOnAcceptDrop;

	SLATE_BEGIN_ARGS(STheatreUsdTreeRow)
	{}
		SLATE_EVENT(FTheatreUsdOnCanAcceptDrop, OnCanAcceptDrop)
		SLATE_EVENT(FTheatreUsdOnAcceptDrop, OnAcceptDrop)
		SLATE_EVENT(FOnDragDetected, OnDragDetected)
		SLATE_EVENT(FOnTableRowDragEnter, OnDragEnter)
		SLATE_EVENT(FOnTableRowDragLeave, OnDragLeave)
		SLATE_EVENT(FOnTableRowDrop, OnDrop)
	SLATE_END_ARGS()

	void Construct(
		const FArguments& InArgs,
		ItemType InTreeItem,
		const TSharedRef<STableViewBase>& OwnerTable,
		TSharedPtr<FTheatreSharedUsdTreeData> InSharedData
	)
	{
		TreeItem = InTreeItem;
		SharedData = InSharedData;

		SMultiColumnTableRow<ItemType>::Construct(
			typename SMultiColumnTableRow<ItemType>::FArguments()
			.OnCanAcceptDrop(InArgs._OnCanAcceptDrop)
			.OnAcceptDrop(InArgs._OnAcceptDrop)
			.OnDragDetected(InArgs._OnDragDetected)
			.OnDragEnter(InArgs._OnDragEnter)
			.OnDragLeave(InArgs._OnDragLeave)
			.OnDrop(InArgs._OnDrop),
			OwnerTable
		);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override;

private:
	TSharedPtr<FTheatreSharedUsdTreeData> SharedData;
	TSharedPtr<typename ItemType::ElementType> TreeItem;
};


template <typename ItemType>
TSharedRef<SWidget> STheatreUsdTreeRow<ItemType>::GenerateWidgetForColumn(const FName& ColumnName)
{
	TSharedRef<SWidget> ColumnWidget = SNullWidget::NullWidget;

	if (SharedData && SharedData->Columns.Contains(ColumnName))
	{
		ColumnWidget = SharedData->Columns[ColumnName]->GenerateWidget(
			StaticCastSharedPtr<ITheatreUsdTreeViewItem>(TSharedPtr<typename ItemType::ElementType>(TreeItem)),
			this->SharedThis(this)
		);
	}

	if (SharedData->Columns[ColumnName]->bIsMainColumn)
	{
		return SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(6, 0, 0, 0)
			[
				SNew(SExpanderArrow, this->SharedThis(this))
				.IndentAmount(12)
			]
			+SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				ColumnWidget
			];
	}
	else
	{
		return SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.AutoWidth()
			[
				ColumnWidget
			];
	}
}
