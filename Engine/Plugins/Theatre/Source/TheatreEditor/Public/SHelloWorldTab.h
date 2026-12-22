#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Styling/AppStyle.h"


struct FMyListItem
{
	FString Name;
	FString Variant;
	bool bActive;

	FMyListItem(const FString& InName, const FString& InVariant, bool InActive)
		: Name(InName), Variant(InVariant), bActive(InActive)
	{}
};


class SHelloWorldTab : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SHelloWorldTab) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	
	using FListItemType = TSharedPtr<FMyListItem>;

private:
	TArray<FListItemType> AllItems;	
	// UI
	TSharedPtr<SListView<FListItemType>> ListView;

private:

	TSharedRef<ITableRow> OnGenerateRow(FListItemType InItem, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<SWidget> GenerateWidgetForColumn(FListItemType Item, const FName& ColumnName) const;
};