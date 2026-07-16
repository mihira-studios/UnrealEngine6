// Fill out your copyright notice in the Description page of Project Settings.


#include "TheatreUsdStageTreeView.h"

#include "FTheatreAppStyle.h"
#include "UnrealUSDWrapper.h"
#include "USDAttributeUtils.h"
#include "USDConversionUtils.h"
#include "USDDuplicateType.h"
#include "USDLayerUtils.h"
#include "USDMemory.h"
#include "TheatreUsdPrimViewModel.h"
#include "USDProjectSettings.h"
#include "USDReferenceOptions.h"
#include "USDTypesConversion.h"
#include "UsdWrappers/SdfChangeBlock.h"
#include "UsdWrappers/SdfPath.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

#include "Editor.h"
#include "Framework/Commands/GenericCommands.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Templates/Function.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input//SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/SToolTip.h"

#define LOCTEXT_NAMESPACE "TheatreUsdStageTreeView"

#if USE_USD_SDK

#include "USDIncludesStart.h"
#include "pxr/usd/usdPhysics/tokens.h"
#include "pxr/usd/usdSkel/tokens.h"
#include "USDIncludesEnd.h"
#include "Elements/Common/TypedElementCommonTypes.h"

namespace UE::TheatreUsdStageTreeView::Private
{
	static const FText NoSpecOnLocalLayerStack = LOCTEXT(
		"NoLocalSpecToolTip",
		"This prim needs at least one spec on the stage's local layer stack for this option to be usable."
	);
}

enum class EPayloadsTrigger
{
	Load,
	Unload,
	Toggle
};


class FTheatreUsdStageNameColumn : public FTheatreUsdTreeViewColumn, public TSharedFromThis<FTheatreUsdStageNameColumn>
{
public:
	DECLARE_DELEGATE_TwoParams(FOnPrimNameComitted, const FTheatreUsdPrimViewModelRef&, const FText&);
	FOnPrimNameComitted OnPrimNameComitted;

	DECLARE_DELEGATE_ThreeParams(FOnPrimNameUpdated, const FTheatreUsdPrimViewModelRef&, const FText&, FText& );
	FOnPrimNameUpdated OnPrimNameUpdated;

	TWeakPtr<STheatreUsdStageTreeView> OwnerTree;

	virtual TSharedRef<SWidget> GenerateWidget(const TSharedPtr<ITheatreUsdTreeViewItem> InTreeItem, const TSharedPtr<ITableRow> TableRow) override
	{
		if (!InTreeItem)
		{
			return SNullWidget::NullWidget;
		}

		TSharedPtr<FTheatreUsdPrimViewModel> TreeItem = StaticCastSharedPtr<FTheatreUsdPrimViewModel>(InTreeItem);

		// In the original plugin, this is an editable text block, but
		// we're not allowing editing for now.
		return SNew(SBox)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(TreeItem->RowData, &FTheatreUsdPrimModel::GetName)
				.ColorAndOpacity(this, &FTheatreUsdStageNameColumn::GetTextColor, TreeItem)
			];
	}

protected:
	FSlateColor GetTextColor(TSharedPtr<FTheatreUsdPrimViewModel> TreeItem) const
	{
		FSlateColor TextColor = FSlateColor::UseForeground();
		if (!TreeItem)
			return TextColor;

		//if (TreeItem->RowData->HasCompositionArcs())
		//{
			// Area for when we intend to add composition arc specific styling
		//}
		return TextColor;
	}
};


class FTheatreUsdStagePayloadColumn : public FTheatreUsdTreeViewColumn, public TSharedFromThis<FTheatreUsdStagePayloadColumn>
{
public:
	ECheckBoxState IsChecked(const FTheatreUsdPrimViewModelPtr InTreeItem) const
	{
		ECheckBoxState CheckedState = ECheckBoxState::Unchecked;

		if (InTreeItem && InTreeItem->RowData->HasPayload())
		{
			CheckedState = InTreeItem->RowData->IsLoaded() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
		}

		return CheckedState;
	}

	void OnCheckedPayload(ECheckBoxState NewCheckedState, const FTheatreUsdPrimViewModelPtr TreeItem)
	{
		if (!TreeItem)
			return;

		switch (NewCheckedState)
		{
			case ECheckBoxState::Checked:
				TreeItem->UsdPrim.Load();
				break;
			case ECheckBoxState::Unchecked:
				TreeItem->UsdPrim.Unload();
				break;
			default:
				break;
		}
	}

	virtual TSharedRef<SWidget> GenerateWidget(const TSharedPtr<ITheatreUsdTreeViewItem> InTreeItem, const TSharedPtr<ITableRow> TableRow) override
	{
		const TWeakPtr<FTheatreUsdPrimViewModel> TreeItem = StaticCastSharedPtr<FTheatreUsdPrimViewModel>(InTreeItem);

		TSharedRef<SWidget> Item = SNew(SCheckBox)
			.Visibility_Lambda([TreeItem]() -> EVisibility
			{
				if (const TSharedPtr<FTheatreUsdPrimViewModel> PinnedItem = TreeItem.Pin())
				{
					return PinnedItem->RowData->HasPayload() ? EVisibility::Visible : EVisibility::Collapsed;
				}

				return EVisibility::Collapsed;
			})
			.ToolTipText(LOCTEXT("TogglePayloadToolTip", "Toggle Payload"))
			.IsChecked(this, &FTheatreUsdStagePayloadColumn::IsChecked, StaticCastSharedPtr<FTheatreUsdPrimViewModel>(InTreeItem))
			.OnCheckStateChanged(this, &FTheatreUsdStagePayloadColumn::OnCheckedPayload, StaticCastSharedPtr<FTheatreUsdPrimViewModel>(InTreeItem));

		return Item;
	}
};


class FTheatreUsdStageVisibilityColumn : public FTheatreUsdTreeViewColumn, public TSharedFromThis<FTheatreUsdStageVisibilityColumn>
{
public:
	FReply OnToggleVisibility(const FTheatreUsdPrimViewModelPtr TreeItem)
	{
		FScopedTransaction Transaction(
			FText::Format(LOCTEXT("VisibilityTransaction", "Toggle Visibility of prim '{0}'"), FText::FromName(TreeItem->UsdPrim.GetName()))
		);

		TreeItem->ToggleVisibility();
		return FReply::Handled();
	}

	const FSlateBrush* GetBrush(const FTheatreUsdPrimViewModelPtr TreeItem, const TSharedPtr<SButton> Button) const
	{
		const bool bIsButtonHovered = Button.IsValid() && Button->IsHovered();

		if (TreeItem->RowData->IsVisible())
		{
			return bIsButtonHovered ? FAppStyle::GetBrush("Level.VisibleHighlightIcon16x") : FAppStyle::GetBrush("Level.VisibleIcon16x");
		}
		else
		{
			return bIsButtonHovered ? FAppStyle::GetBrush("Level.NotVisibleHighlightIcon16x") : FAppStyle::GetBrush("Level.NotVisibleIcon16x");
		}
	}

	FSlateColor GetForegroundColor(const FTheatreUsdPrimViewModelPtr Treeitem, const TSharedPtr<ITableRow> TableRow, const TSharedPtr<SButton> Button) const
	{
		if (!Treeitem.IsValid() || !TableRow.IsValid() || !Button.IsValid())
		{
			return FSlateColor::UseForeground();
		}

		const bool bIsRowHovered = TableRow->AsWidget()->IsHovered();
		const bool bIsButtonHovered = Button->IsHovered();
		const bool bIsRowSelected = TableRow->IsItemSelected();
		const bool bIsPrimVisible = Treeitem->RowData->IsVisible();

		if (bIsPrimVisible && !bIsRowHovered && !bIsRowSelected)
		{
			return FLinearColor::Transparent;
		}
		else if (bIsButtonHovered && !bIsRowSelected)
		{
			return FAppStyle::GetSlateColor(TEXT("Colors.ForegroundHover"));
		}

		return FSlateColor::UseForeground();
	}

	virtual TSharedRef<SWidget> GenerateWidget(const TSharedPtr<ITheatreUsdTreeViewItem> InTreeItem, const TSharedPtr<ITableRow> TableTow) override
	{
		if (!InTreeItem)
			return SNullWidget::NullWidget;

		const TSharedPtr<FTheatreUsdPrimViewModel> TreeItem = StaticCastSharedPtr<FTheatreUsdPrimViewModel>(InTreeItem);
		const float ItemSize = FTheatreAppStyle::Get().GetFloat("Theatre.Outliner.ListItemHeight");

		if (!TreeItem->HasVisibilityAttribute())
		{
			return SNew(SBox)
				.HeightOverride(ItemSize)
				.WidthOverride(ItemSize)
				.Visibility(EVisibility::Visible)
				.ToolTip(SNew(SToolTip).Text(LOCTEXT("NoGeomImageable", "Only prims with GeomImageable (or derived schema) have the visibility attribute.")));
		}

		TSharedPtr<SButton> Button = SNew(SButton)
			.ContentPadding(0)
			.ButtonStyle(&FTheatreAppStyle::Get(), "Theatre.Button.NoBorder")
			.OnClicked(this, &FTheatreUsdStageVisibilityColumn::OnToggleVisibility, TreeItem)
			.ToolTip(SNew(SToolTip).Text(LOCTEXT("GeomImageable", "Toggle the visibility of this prim")))
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center);

		TSharedPtr<SImage> Image = SNew(SImage)
			.Image(this, &FTheatreUsdStageVisibilityColumn::GetBrush, TreeItem, Button)
			.ColorAndOpacity(this, &FTheatreUsdStageVisibilityColumn::GetForegroundColor, TreeItem, TableTow, Button);

		Button->SetContent(Image.ToSharedRef());

		return SNew(SBox)
			.HeightOverride(ItemSize)
			.WidthOverride(ItemSize)
			.Visibility(EVisibility::Visible)
			[
				Button.ToSharedRef()
			];
	}
};


class FTheatreUsdStagePrimTypeColumn : public FTheatreUsdTreeViewColumn
{
public:
	virtual TSharedRef<SWidget> GenerateWidget(const TSharedPtr<ITheatreUsdTreeViewItem> InTreeItem, const TSharedPtr<ITableRow> TableRow) override
	{
		TSharedPtr<FTheatreUsdPrimViewModel> TreeItem = StaticCastSharedPtr<FTheatreUsdPrimViewModel>(InTreeItem);

		return SNew(SBox)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(TreeItem->RowData, &FTheatreUsdPrimModel::GetType)
			];
	}
};


void STheatreUsdStageTreeView::Construct(const FArguments& InArgs)
{
	STheatreUsdOutlinerTreeView::Construct(STheatreUsdOutlinerTreeView::FArguments());

	// Construct the context menu
	//OnContextMenuOpening = FOnContextMenuOpening::CreateSP(this, &STheatreUsdStageTreeView::ConstructPrimContextMenu);

	OnSelectionChanged = FOnSelectionChanged::CreateLambda(
		[this](FTheatreUsdPrimViewModelPtr UsdStageTreeItem, ESelectInfo::Type SelectionType)
		{
			FString SelectedPrimPath;

			if (UsdStageTreeItem)
			{
				SelectedPrimPath = UsdToUnreal::ConvertPath(UsdStageTreeItem->UsdPrim.GetPrimPath());
			}

			TArray<FString> SelectedPrimPaths = GetSelectedPrimPaths();
			this->OnPrimSelectionChanged.ExecuteIfBound(SelectedPrimPaths);
		}
	);

	OnExpansionChanged = FOnExpansionChanged::CreateLambda(
	[this](const FTheatreUsdPrimViewModelPtr& UsdPrimViewModel, bool bIsExpanded)
		{
			if (!UsdPrimViewModel)
				return;

			const UE::FUsdPrim& Prim = UsdPrimViewModel->UsdPrim;
			if (!Prim)
				return;

			UsdPrimViewModel->SetIsExpanded(bIsExpanded);

			// For the root, we'll want to manually expand it, but then, we would also *like* to
			// remember if the user closed it or not. Everything else, we leave the node on collapsed,
			// unless we record it has been expanded
			if (Prim.IsPseudoRoot())
			{
				RootWasExpanded = bIsExpanded;
			}
			else
			{
				const FString& PrimPath = Prim.GetPrimPath().GetString();
				if (bIsExpanded)
				{
					ExpandedPrimPaths.Add(PrimPath);
				}
				else
				{
					ExpandedPrimPaths.Remove(PrimPath);
				}
			}
		}
	);

	OnPrimSelectionChanged = InArgs._OnPrimSelectionChanged;

	PostUndoRedoHandle = FEditorDelegates::PostUndoRedo.AddLambda(
		[this]()
		{
			RequestExpansionStateRestore();
		}
	);

	// Add UI Commands like Cut, Copy, Paste here
	UICommandList = MakeShared<FUICommandList>();
	/*UICommandList->MapAction(
		FGenericCommands::Get().Duplicate,
		FExecuteAction::CreateSP(this, &STheatreUsdStageTreeView::OnDuplicatePrim),
		FCanExecuteAction::CreateSP(this, &STheatreUsdStageTreeView::DoesPrimHaveSpecOnLocalLayerStack)
	);*/
	/*UICommandList->MapAction(
		FGenericCommands::Get().Delete,
		FExecuteAction::CreateSP(this, &STheatreUsdStageTreeView::OnDeletePrim),
		FCanExecuteAction::CreateSP(this, &STheatreUsdStageTreeView::DoesPrimHaveSpecOnLocalLayerStack)
	);*/
}

STheatreUsdStageTreeView::~STheatreUsdStageTreeView()
{
	FEditorDelegates::PostUndoRedo.Remove(PostUndoRedoHandle);
	HeaderRowWidget->ClearColumns();
}

TSharedRef<ITableRow> STheatreUsdStageTreeView::OnGenerateRow(FTheatreUsdPrimViewModelRef InDisplayNode, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(STheatreUsdTreeRow<FTheatreUsdPrimViewModelRef>, InDisplayNode, OwnerTable, SharedData);
}

void STheatreUsdStageTreeView::OnGetChildren(FTheatreUsdPrimViewModelRef InParent, TArray<FTheatreUsdPrimViewModelRef>& OutChildren) const
{
	for (const FTheatreUsdPrimViewModelRef& ChildViewModel : InParent->UpdateChildren())
	{
		OutChildren.Add(ChildViewModel);
	}
}

void STheatreUsdStageTreeView::Refresh(const UE::FUsdStageWeak& NewStage)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(STheatreUsdStageTreeView::Refresh);

	UE::FUsdStageWeak OldStage = RootItems.Num() > 0 ? RootItems[0]->UsdStage : UE::FUsdStageWeak();

	RootItems.Empty();

	UsdStage = NewStage;

	if (OldStage != NewStage)
	{
		RootWasExpanded.Reset();
		ExpandedPrimPaths.Reset();
	}

	if (NewStage)
	{
		if (UE::FUsdPrim RootPrim = NewStage.GetPseudoRoot())
		{
			RootItems.Add(MakeShared<FTheatreUsdPrimViewModel>(nullptr, UsdStage, RootPrim));
		}

		RequestExpansionStateRestore();
	}
}

void STheatreUsdStageTreeView::RefreshPrim(const FString& PrimPath, bool bResync)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(STheatreUsdStageTreeView::RefreshPrim);

	FScopedUnrealAllocs UnrealAllocs; //RefreshPrim can be called by a delegate for which we don't know the active allocator

	FTheatreUsdPrimViewModelPtr FoundItem = GetItemFromPrimPath(PrimPath);
	if (FoundItem.IsValid())
	{
		FoundItem->RefreshData(true);

		// Item doesn't match any prim, needs to be removed
		if (!FoundItem->UsdPrim)
		{
			if (FoundItem->ParentItem)
			{
				FoundItem->ParentItem->RefreshData(true);
			}
			else
			{
				RootItems.Remove(FoundItem.ToSharedRef());
			}
		}
	}
	// Can't find the target prim, so do a full refresh
	else
	{
		FWriteScopeLock StageTreeViewLock{RefreshStateLock};
		bNeedsFullUpdate = true;
	}

	if (bResync)
	{
		FWriteScopeLock StageTreeViewLock{RefreshStateLock};
		bNeedsFullUpdate = true;
	}
}

FTheatreUsdPrimViewModelPtr STheatreUsdStageTreeView::GetItemFromPrimPath(const FString& PrimPath)
{
	FScopedUnrealAllocs UnrealAllocs;

	UE::FSdfPath UsdPrimPath(*PrimPath);
	if (!UsdStage.GetPrimAtPath(UsdPrimPath))
		return nullptr;

	TFunction<FTheatreUsdPrimViewModelPtr(const UE::FSdfPath&, const FTheatreUsdPrimViewModelRef&)> FindTreeItemFromPrimPath;
	FindTreeItemFromPrimPath = [&FindTreeItemFromPrimPath,
								this](const UE::FSdfPath& UsdPrimPath, const FTheatreUsdPrimViewModelRef& ItemRef) -> FTheatreUsdPrimViewModelPtr
	{
		UE::FSdfPath ItemPath = ItemRef->UsdPrim.GetPrimPath();
		if (ItemPath == UsdPrimPath)
		{
			return ItemRef;
		}
		else if (UsdPrimPath.HasPrefix(ItemPath))
		{
			// If we're past the check at the top of this function we know we have a prim for this path.
			// If we do, then we *must* be able to generate a FTheatreUsdPrimViewModelPtr for it (if we dig deep enough),
			// so let's expand ItemRef's parent on-demand, so that we generate our children that we can step into
			if (!ItemRef->ShouldGenerateChildren() && ItemRef->ParentItem)
			{
				SetItemExpansion(StaticCastSharedRef<FTheatreUsdPrimViewModel>(ItemRef->ParentItem->AsShared()), true);
			}

			for (FTheatreUsdPrimViewModelRef ChildItem : ItemRef->Children)
			{
				if (FTheatreUsdPrimViewModelPtr ChildValue = FindTreeItemFromPrimPath(UsdPrimPath, ChildItem))
				{
					return ChildValue;
				}
			}
		}
		return {};
	};

	FTheatreUsdPrimViewModelPtr FoundItem = nullptr;
	for (FTheatreUsdPrimViewModelRef RootItem : this->RootItems)
	{
		UE::FSdfPath PrimPathToSearch = UsdPrimPath;

		FoundItem = FindTreeItemFromPrimPath(PrimPathToSearch, RootItem);

		// if we haven't found an item, try finding an item for an ancestor
		while (!FoundItem.IsValid())
		{
			UE::FSdfPath ParentPrimPath = PrimPathToSearch.GetParentPath();
			if (ParentPrimPath == PrimPathToSearch)
			{
				break;
			}
			PrimPathToSearch = MoveTemp(ParentPrimPath);
			FoundItem = FindTreeItemFromPrimPath(PrimPathToSearch, RootItem);
		}

		if (FoundItem.IsValid())
		{
			break;
		}
	}

	return FoundItem;
}

void STheatreUsdStageTreeView::SelectItemsInternal(const TArray<FTheatreUsdPrimViewModelRef>& ItemsToSelect)
{
	if (ItemsToSelect.Num() > 0)
	{
		// Clear selection without emitting events; we'll emit new events with item selection
		// This prevents a UI blink as OnPrimSelectionChanged would otherwise fire for
		// ClearSelection()
		Private_ClearSelection();

		const bool bSelected = true;
		SetItemSelection(ItemsToSelect, bSelected);
		ScrollItemIntoView(ItemsToSelect.Last());
	}
	else
	{
		ClearSelection();

		// ClearSelection() will not fire the OnSelectionChanged event in case we have nothing selected,
		// but we need to do that to refresh prim properties panel to display the stage properties instead
		OnPrimSelectionChanged.ExecuteIfBound({});
	}
}

void STheatreUsdStageTreeView::SetSelectedPrimPaths(const TArray<FString>& PrimPaths)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SetSelectedPrims);

	TArray<FTheatreUsdPrimViewModelRef> ItemsToSelect;
	ItemsToSelect.Reserve(PrimPaths.Num());

	for (const FString& PrimPath : PrimPaths)
	{
		if (FTheatreUsdPrimViewModelPtr FoundItem = GetItemFromPrimPath(PrimPath))
		{
			ItemsToSelect.Add(FoundItem.ToSharedRef());
		}
	}

	SelectItemsInternal(ItemsToSelect);
}

void STheatreUsdStageTreeView::SetSelectedPrims(const TArray<UE::FUsdPrim>& Prims)
{
	TArray<FString> PrimPaths;
	PrimPaths.Reserve(Prims.Num());
	for (const UE::FUsdPrim& Prim : Prims)
	{
		PrimPaths.Add(Prim.GetPrimPath().GetString());
	}

	SetSelectedPrimPaths(PrimPaths);
}

TArray<FString> STheatreUsdStageTreeView::GetSelectedPrimPaths()
{
	TArray<FString> SelectedPrimPaths;
	SelectedPrimPaths.Reserve(GetNumItemsSelected());

	for (FTheatreUsdPrimViewModelRef SelectedItem : GetSelectedItems())
	{
		SelectedPrimPaths.Add(SelectedItem->UsdPrim.GetPrimPath().GetString());
	}

	return SelectedPrimPaths;
}

TArray<UE::FUsdPrim> STheatreUsdStageTreeView::GetSelectedPrims()
{
	TArray<UE::FUsdPrim> SelectedPrims;
	SelectedPrims.Reserve(GetNumItemsSelected());

	for (FTheatreUsdPrimViewModelRef SelectedItem : GetSelectedItems())
	{
		SelectedPrims.Add(SelectedItem->UsdPrim);
	}

	return SelectedPrims;
}

FReply STheatreUsdStageTreeView::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (UICommandList->ProcessCommandBindings(InKeyEvent))
	{
		return FReply::Handled();
	}

	return STheatreUsdOutlinerTreeView::OnKeyDown(MyGeometry, InKeyEvent);
}

void STheatreUsdStageTreeView::ScrollItemIntoView(FTheatreUsdPrimViewModelRef TreeItem)
{
	FTheatreUsdPrimViewModel* Parent = TreeItem->ParentItem;
	while (Parent)
	{
		SetItemExpansion(StaticCastSharedRef<FTheatreUsdPrimViewModel>(Parent->AsShared()), true);
		Parent = Parent->ParentItem;
	}

	RequestScrollIntoView(TreeItem);
}

void STheatreUsdStageTreeView::OnTreeItemScrolledIntoView(FTheatreUsdPrimViewModelRef TreeItem, const TSharedPtr<ITableRow>& Widget)
{
	// Implemented mainly for rename in the main plugin (?)
}

void STheatreUsdStageTreeView::SetupColumns()
{
	HeaderRowWidget->ClearColumns();

	SHeaderRow::FColumn::FArguments VisibilityColumnArguments;
	VisibilityColumnArguments.FixedWidth(24.f);
	AddColumn(TEXT("Visibility"), FText(), MakeShared<FTheatreUsdStageVisibilityColumn>(), VisibilityColumnArguments);
	
	{
		TSharedRef<FTheatreUsdStageNameColumn> PrimNameColumn = MakeShared<FTheatreUsdStageNameColumn>();
		PrimNameColumn->OwnerTree = SharedThis(this);
		PrimNameColumn->bIsMainColumn = true;

		SHeaderRow::FColumn::FArguments PrimNameColumnArguments;
		PrimNameColumnArguments.FillWidth(70.f);

		AddColumn(TEXT("Prim"), LOCTEXT("SceneObjects", "Scene Objects"), PrimNameColumn, PrimNameColumnArguments);
	}

	SHeaderRow::FColumn::FArguments PayloadColumnArguments;
	PayloadColumnArguments.FixedWidth(24.f).HAlignHeader(HAlign_Center).HAlignCell(HAlign_Center);
	AddColumn(TEXT("Payload"), LOCTEXT("Payload", "P"), MakeShared<FTheatreUsdStagePayloadColumn>(), PayloadColumnArguments);
}

void STheatreUsdStageTreeView::OnAddChildPrim()
{
	TArray<FTheatreUsdPrimViewModelRef> MySelectedItems = GetSelectedItems();

	if (MySelectedItems.Num() > 0)
	{
		for (FTheatreUsdPrimViewModelRef SelectedItem : MySelectedItems)
		{
			FTheatreUsdPrimViewModelRef TreeItem = MakeShared<FTheatreUsdPrimViewModel>(&SelectedItem.Get(), SelectedItem->UsdStage);
			SelectedItem->Children.Add(TreeItem);

			ScrollItemIntoView(TreeItem);
		}
	}
	// Add a new top-level prim
	else
	{
		FTheatreUsdPrimViewModelRef TreeItem = MakeShared<FTheatreUsdPrimViewModel>(nullptr, UsdStage);
		RootItems.Add(TreeItem);

		ScrollItemIntoView(TreeItem);
	}

	RequestTreeRefresh();
}

void STheatreUsdStageTreeView::OnSetCollapsingPreference(UsdUtils::ECollapsingPreference Preference)
{
	if (!UsdStage)
		return;

	TArray<FTheatreUsdPrimViewModelRef> MySelectedItems = GetSelectedItems();
	for (FTheatreUsdPrimViewModelRef SelectedItem : MySelectedItems)
	{
		if (UsdUtils::NotifyIfInstanceProxy(SelectedItem->UsdPrim))
		{
			return;
		}
	}

	FScopedTransaction Transaction(LOCTEXT("SetCollapsingPreferenceTransaction", "Set Collapsing Preference"));
	for (FTheatreUsdPrimViewModelRef SelectedItem : MySelectedItems)
	{
		UsdUtils::SetCollapsingPreference(SelectedItem->UsdPrim, Preference);
	}
}

bool STheatreUsdStageTreeView::CanAddChildPrim() const
{
	if (!UsdStage)
		return false;

	TArray<FTheatreUsdPrimViewModelRef> MySelectedItems = GetSelectedItems();

	// Allow adding for new top level prims
	if (MySelectedItems.IsEmpty())
	{
		return true;
	}
	else
	{
		if (MySelectedItems.Num() > 1)
		{
			return false;
		}

		if (!MySelectedItems[0]->UsdPrim.IsValid())
		{
			return false;
		}
	}

	return true;
}

bool STheatreUsdStageTreeView::DoesPrimExistOnStage() const
{
	if (!UsdStage || !UsdStage.IsEditTargetValid())
		return false;

	TArray<FTheatreUsdPrimViewModelRef> MySelectedItems = GetSelectedItems();

	for (FTheatreUsdPrimViewModelRef SelectedItem : MySelectedItems)
	{
		if (!SelectedItem->UsdPrim.IsPseudoRoot() && SelectedItem->UsdPrim.IsValid())
		{
			return true;
		}
	}

	return false;
}

bool STheatreUsdStageTreeView::DoesPrimExistOnTarget() const
{
	if (!UsdStage || !UsdStage.IsEditTargetValid())
		return false;

	TArray<FTheatreUsdPrimViewModelRef> MySelectedItems = GetSelectedItems();

	for (FTheatreUsdPrimViewModelRef SelectedItem : MySelectedItems)
	{
		UE::FSdfPath SpecPath = UsdUtils::GetPrimSpecPathForLayer(SelectedItem->UsdPrim, UsdStage.GetEditTarget());
		if (!SpecPath.IsAbsoluteRootPath() && !SpecPath.IsEmpty())
		{
			return true;
		}
	}

	return false;
}

bool STheatreUsdStageTreeView::DoesPrimHaveSpecOnLocalLayerStack() const
{
	for (FTheatreUsdPrimViewModelRef SelectedItem : GetSelectedItems())
	{
		if (SelectedItem->HasSpecOnLocalLayer())
		{
			return true;
		}
	}

	return false;
}

bool STheatreUsdStageTreeView::DoesPrimHavePayloadOnLocalLayerStack() const
{
	for (FTheatreUsdPrimViewModelRef SelectedItem : GetSelectedItems())
	{
		if (SelectedItem->HasPayloadsOnLocalLayer())
		{
			return true;
		}
	}

	return false;
}

bool STheatreUsdStageTreeView::DoSelectedPrimsHaveCollapsingPreference(UsdUtils::ECollapsingPreference Preference) const
{
	TArray<FTheatreUsdPrimViewModelRef> MySelectedItems = GetSelectedItems();

	if (MySelectedItems.Num() == 0)
	{
		return false;
	}

	for (FTheatreUsdPrimViewModelRef SelectedItem : MySelectedItems)
	{
		UsdUtils::ECollapsingPreference PrimPreference = UsdUtils::GetCollapsingPreference(SelectedItem->UsdPrim);
		if (PrimPreference != Preference)
		{
			return false;
		}
	}

	return true;
}

void STheatreUsdStageTreeView::RequestExpansionStateRestore()
{
	bNeedExpansionStateRefresh = true;
}

void STheatreUsdStageTreeView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	// Restore expansion states.
	//
	// We do this on tick so that we only do at most one of these per frame, and also so that we do it as delayed
	// as possible, as during some busy transitions like undo/redo we may end up creating new FUsdPrimViewModels,
	// and we only want to try restoring these expansion states after all FUsdPrimViewModels have been created
	if (bNeedExpansionStateRefresh)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(STheatreUsdOutlinerTreeView::RestoreExpansionStates);

		// We should have only one root item, and it should be the expanded by default unless it was manually collapsed
		if (RootItems.Num() > 0)
		{
			const UE::FUsdPrim& RootPrim = RootItems[0]->UsdPrim;
			if (RootPrim.IsPseudoRoot())
			{
				const bool bShouldExpand = true;

				const bool bDefaultValue = true;
				if (RootWasExpanded.Get(bDefaultValue))
				{
					SetItemExpansion(RootItems[0], bShouldExpand);
				}
				else
				{
					SetItemExpansion(RootItems[0], !bShouldExpand);
				}
			}
		}

		TFunction<void(const FTheatreUsdPrimViewModelRef&)> SetExpansionRecursive = [&](const FTheatreUsdPrimViewModelRef& Item)
		{
			if (const UE::FUsdPrim& Prim = Item->UsdPrim)
			{
				if (ExpandedPrimPaths.Contains(Prim.GetPrimPath().GetString()))
				{
					const bool bShouldExpand = true;
					SetItemExpansion(Item, bShouldExpand);
				}
			}

			for (const FTheatreUsdPrimViewModelRef& Child : Item->Children)
			{
				SetExpansionRecursive(Child);
			}
		};

		for (const FTheatreUsdPrimViewModelRef& RootItem : RootItems)
		{
			SetExpansionRecursive(RootItem);
		}

		bNeedExpansionStateRefresh = false;
	}

	STheatreUsdOutlinerTreeView<FTheatreUsdPrimViewModelRef>::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
}

#endif

#undef LOCTEXT_NAMESPACE