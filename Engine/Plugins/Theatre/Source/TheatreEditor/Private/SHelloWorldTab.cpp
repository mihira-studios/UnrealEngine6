#include "SHelloWorldTab.h"
#include "Widgets/Input/SCheckBox.h"


void SHelloWorldTab::Construct(const FArguments& InArgs)
{
	// Dummy data
	AllItems = {
		MakeShared<FMyListItem>(TEXT("SM_Chair_01"), TEXT("base"), true),
		MakeShared<FMyListItem>(TEXT("MI_Wood"), TEXT("Oak"), true),
		MakeShared<FMyListItem>(TEXT("T_Logo"), TEXT("base"), false),
		MakeShared<FMyListItem>(TEXT("BP_Door"), TEXT("base"), true),
		MakeShared<FMyListItem>(TEXT("SK_Mannequin"), TEXT("base"), false)
	};

	ChildSlot
	[
		SNew(SBorder)
		.Padding(8.0f)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		[
			SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f)
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("Project Assets")))
				.Font(FAppStyle::GetFontStyle("HeadingSmall"))
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SAssignNew(ListView, SListView<FListItemType>)
				.ListItemsSource(&AllItems)
				.SelectionMode(ESelectionMode::Single)
				.OnGenerateRow(this, &SHelloWorldTab::OnGenerateRow)
				.HeaderRow
				(
					SNew(SHeaderRow)
					+ SHeaderRow::Column("Name").DefaultLabel(FText::FromString("Name")).FillWidth(0.3f)
					+ SHeaderRow::Column("Variant").DefaultLabel(FText::FromString("Variant")).FillWidth(0.3f)
					+ SHeaderRow::Column("Active").DefaultLabel(FText::FromString("Active")).FillWidth(0.4f)
				)
			]
		]
	];
}


TSharedRef<ITableRow> SHelloWorldTab::OnGenerateRow(FListItemType Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(STableRow<FListItemType>, OwnerTable)
		.Style(&FCoreStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.Row"))
		.Padding(2)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)[GenerateWidgetForColumn(Item, "Name")]
			+ SHorizontalBox::Slot().FillWidth(1)[GenerateWidgetForColumn(Item, "Variant")]
			+ SHorizontalBox::Slot().FillWidth(1)[GenerateWidgetForColumn(Item, "Active")]
		];
}


TSharedRef<SWidget> SHelloWorldTab::GenerateWidgetForColumn(FListItemType Item, const FName& ColumnName) const
{
	if (ColumnName == "Name")
	{
		return SNew(STextBlock).Text(FText::FromString(Item->Name));
	}
	else if (ColumnName == "Variant")
	{
		return SNew(STextBlock).Text(FText::FromString(Item->Variant));
	}
	else if (ColumnName == "Active")
	{
		return SNew(SCheckBox)
			.IsChecked(Item->bActive ? ECheckBoxState::Checked : ECheckBoxState::Unchecked)
			.IsEnabled(true);
	}

	return SNullWidget::NullWidget;
}