// Fill out your copyright notice in the Description page of Project Settings.


#include "TheatreUsdStageTreeView.h"

#include "FTheatreAppStyle.h"
#include "TheatreUsdOutlinerViewModels.h"
#include "TheatreUsdStageVm.h"

#include "Framework/Commands/UICommandList.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/SToolTip.h"

#define LOCTEXT_NAMESPACE "TheatreUsdStageTreeView"

#if USE_USD_SDK

namespace TheatreUsdStageTreeViewColumns
{
	static const FName Visibility(TEXT("Visibility"));
	static const FName Prim(TEXT("Prim"));
	static const FName Payload(TEXT("Payload"));
}

// Row widget for the VM-backed tree. Column widgets read FNodeSnapshot fields by FNodeId at
// render time (TAttribute lambdas) — nothing here caches presentation data across batches;
// FTheatreVmTreeItem itself deliberately holds nothing but structural identity (see
// TheatreVmTreeBinder.h). This replaces the pre-migration FTheatreUsdTreeViewColumn subclasses
// (FTheatreUsdStageNameColumn/PayloadColumn/VisibilityColumn): those cast their tree item to
// ITheatreUsdTreeViewItem (STheatreUsdTreeRow<ItemType>::GenerateWidgetForColumn, in
// TheatreUsdOutliner's — off-limits for this module to touch — TheatreUsdOutlinerTreeView.h),
// and FTheatreVmTreeItem does not derive from that interface. Rather than add an inheritance
// dependency to an off-limits header, this row bypasses that indirection entirely and builds
// its column widgets directly; SetupColumns() below talks to HeaderRowWidget directly for the
// same reason (see the migration step 6 report for the full write-up of this choice).
class FTheatreVmStageTreeRow : public SMultiColumnTableRow<TSharedPtr<FTheatreVmTreeItem>>
{
public:
	SLATE_BEGIN_ARGS(FTheatreVmStageTreeRow)
	{
	}
	SLATE_END_ARGS()

	void Construct(
		const FArguments& InArgs,
		const TSharedRef<STableViewBase>& OwnerTable,
		TSharedPtr<FTheatreVmTreeItem> InItem,
		TWeakPtr<FTheatreUsdStageVm> InStoreWeak)
	{
		Item = InItem;
		StoreWeak = InStoreWeak;
		SMultiColumnTableRow<TSharedPtr<FTheatreVmTreeItem>>::Construct(FSuperRowType::FArguments(), OwnerTable);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
	{
		if (ColumnName == TheatreUsdStageTreeViewColumns::Visibility)
		{
			return BuildVisibilityWidget();
		}
		if (ColumnName == TheatreUsdStageTreeViewColumns::Prim)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(6, 0, 0, 0)
				[
					SNew(SExpanderArrow, SharedThis(this))
					.IndentAmount(12)
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					BuildNameWidget()
				];
		}
		if (ColumnName == TheatreUsdStageTreeViewColumns::Payload)
		{
			return BuildPayloadWidget();
		}
		return SNullWidget::NullWidget;
	}

private:
	TSharedRef<SWidget> BuildNameWidget() const
	{
		TWeakPtr<FTheatreUsdStageVm> WeakStore = StoreWeak;
		TSharedPtr<FTheatreVmTreeItem> RowItem = Item;
		return SNew(SBox)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text_Lambda(
					[WeakStore, RowItem]() -> FText
					{
						if (const TSharedPtr<FTheatreUsdStageVm> Store = WeakStore.Pin())
						{
							if (RowItem.IsValid())
							{
								if (const TheatreVm::FNodeSnapshot* Snapshot = Store->FindNode(RowItem->Id))
								{
									return FText::FromName(Snapshot->Name);
								}
							}
						}
						return FText::GetEmpty();
					})
			];
	}

	TSharedRef<SWidget> BuildPayloadWidget() const
	{
		TWeakPtr<FTheatreUsdStageVm> WeakStore = StoreWeak;
		TSharedPtr<FTheatreVmTreeItem> RowItem = Item;
		return SNew(SCheckBox)
			.Visibility_Lambda(
				[WeakStore, RowItem]() -> EVisibility
				{
					if (const TSharedPtr<FTheatreUsdStageVm> Store = WeakStore.Pin())
					{
						if (RowItem.IsValid())
						{
							if (const TheatreVm::FNodeSnapshot* Snapshot = Store->FindNode(RowItem->Id))
							{
								return Snapshot->bHasAuthoredPayloads ? EVisibility::Visible : EVisibility::Collapsed;
							}
						}
					}
					return EVisibility::Collapsed;
				})
			.ToolTipText(LOCTEXT("TogglePayloadToolTip", "Toggle Payload"))
			.IsChecked_Lambda(
				[WeakStore, RowItem]() -> ECheckBoxState
				{
					if (const TSharedPtr<FTheatreUsdStageVm> Store = WeakStore.Pin())
					{
						if (RowItem.IsValid())
						{
							if (const TheatreVm::FNodeSnapshot* Snapshot = Store->FindNode(RowItem->Id))
							{
								return Snapshot->bPayloadLoaded ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
							}
						}
					}
					return ECheckBoxState::Unchecked;
				})
			.OnCheckStateChanged_Lambda(
				[WeakStore, RowItem](ECheckBoxState NewState)
				{
					if (NewState == ECheckBoxState::Undetermined)
					{
						return;
					}
					if (const TSharedPtr<FTheatreUsdStageVm> Store = WeakStore.Pin())
					{
						if (RowItem.IsValid())
						{
							// Session-state op: routes through the store, never direct pxr from
							// the panel (CLAUDE.md "Agent Surface" / ADR-07 split-by-weight).
							Store->SetPayloadLoaded(RowItem->Id, NewState == ECheckBoxState::Checked);
						}
					}
				});
	}

	TSharedRef<SWidget> BuildVisibilityWidget()
	{
		TWeakPtr<FTheatreUsdStageVm> WeakStore = StoreWeak;
		TSharedPtr<FTheatreVmTreeItem> RowItem = Item;
		const float ItemSize = FTheatreAppStyle::Get().GetFloat("Theatre.Outliner.ListItemHeight");

		bool bHasVisibilityAttr = false;
		if (const TSharedPtr<FTheatreUsdStageVm> Store = WeakStore.Pin())
		{
			if (RowItem.IsValid())
			{
				if (const TheatreVm::FNodeSnapshot* Snapshot = Store->FindNode(RowItem->Id))
				{
					bHasVisibilityAttr = Snapshot->bHasVisibilityAttr;
				}
			}
		}

		if (!bHasVisibilityAttr)
		{
			return SNew(SBox)
				.HeightOverride(ItemSize)
				.WidthOverride(ItemSize)
				.Visibility(EVisibility::Visible)
				.ToolTip(SNew(SToolTip).Text(LOCTEXT("NoGeomImageable", "Only prims with GeomImageable (or derived schema) have the visibility attribute.")));
		}

		TSharedRef<SButton> Button = SNew(SButton)
			.ContentPadding(0)
			.ButtonStyle(&FTheatreAppStyle::Get(), "Theatre.Button.NoBorder")
			.OnClicked_Lambda(
				[WeakStore, RowItem]() -> FReply
				{
					if (const TSharedPtr<FTheatreUsdStageVm> Store = WeakStore.Pin())
					{
						if (RowItem.IsValid())
						{
							if (const TheatreVm::FNodeSnapshot* Snapshot = Store->FindNode(RowItem->Id))
							{
								Store->SetVisibility(RowItem->Id, !Snapshot->bComputedVisible);
							}
						}
					}
					return FReply::Handled();
				})
			.ToolTip(SNew(SToolTip).Text(LOCTEXT("GeomImageable", "Toggle the visibility of this prim")))
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center);

		TWeakPtr<SButton> WeakButton = Button;
		TSharedRef<SImage> Image = SNew(SImage)
			.Image_Lambda(
				[WeakStore, RowItem, WeakButton]() -> const FSlateBrush*
				{
					const TSharedPtr<SButton> PinnedButton = WeakButton.Pin();
					const bool bIsButtonHovered = PinnedButton.IsValid() && PinnedButton->IsHovered();
					bool bIsVisible = true;
					if (const TSharedPtr<FTheatreUsdStageVm> Store = WeakStore.Pin())
					{
						if (RowItem.IsValid())
						{
							if (const TheatreVm::FNodeSnapshot* Snapshot = Store->FindNode(RowItem->Id))
							{
								bIsVisible = Snapshot->bComputedVisible;
							}
						}
					}
					if (bIsVisible)
					{
						return bIsButtonHovered ? FAppStyle::GetBrush("Level.VisibleHighlightIcon16x") : FAppStyle::GetBrush("Level.VisibleIcon16x");
					}
					return bIsButtonHovered ? FAppStyle::GetBrush("Level.NotVisibleHighlightIcon16x") : FAppStyle::GetBrush("Level.NotVisibleIcon16x");
				})
			.ColorAndOpacity_Lambda(
				[this, WeakStore, RowItem, WeakButton]() -> FSlateColor
				{
					const TSharedPtr<SButton> PinnedButton = WeakButton.Pin();
					if (!PinnedButton.IsValid())
					{
						return FSlateColor::UseForeground();
					}
					const bool bIsRowHovered = AsWidget()->IsHovered();
					const bool bIsButtonHovered = PinnedButton->IsHovered();
					const bool bIsRowSelected = IsItemSelected();
					bool bIsVisible = true;
					if (const TSharedPtr<FTheatreUsdStageVm> Store = WeakStore.Pin())
					{
						if (RowItem.IsValid())
						{
							if (const TheatreVm::FNodeSnapshot* Snapshot = Store->FindNode(RowItem->Id))
							{
								bIsVisible = Snapshot->bComputedVisible;
							}
						}
					}
					if (bIsVisible && !bIsRowHovered && !bIsRowSelected)
					{
						return FLinearColor::Transparent;
					}
					if (bIsButtonHovered && !bIsRowSelected)
					{
						return FAppStyle::GetSlateColor(TEXT("Colors.ForegroundHover"));
					}
					return FSlateColor::UseForeground();
				});

		Button->SetContent(Image);

		return SNew(SBox)
			.HeightOverride(ItemSize)
			.WidthOverride(ItemSize)
			.Visibility(EVisibility::Visible)
			[
				Button
			];
	}

	TSharedPtr<FTheatreVmTreeItem> Item;
	TWeakPtr<FTheatreUsdStageVm> StoreWeak;
};


void STheatreUsdStageTreeView::Construct(const FArguments& InArgs)
{
	STheatreUsdOutlinerTreeView::Construct(STheatreUsdOutlinerTreeView::FArguments());

	OnSelectionChanged = FOnSelectionChanged::CreateSP(this, &STheatreUsdStageTreeView::HandleSelectionChanged);
	OnExpansionChanged = FOnExpansionChanged::CreateSP(this, &STheatreUsdStageTreeView::HandleExpansionChanged);

	const TSharedRef<FTheatreUsdStageVm> LocalStore = FTheatreUsdOutlinerViewModelsModule::Get().GetStageVm();
	Binding = LocalStore->CreateBinding(TEXT("StageOutliner"));

	TreeBinder = MakeUnique<FTheatreVmTreeBinder>(
		Binding.ToSharedRef(),
		[this]()
		{
			// The base template's own TreeItemsSource is bound to &this->RootItems at
			// Construct time (STheatreUsdOutlinerTreeView<ItemType>::Construct, off-limits to
			// touch — TheatreUsdOutliner module) — sync it from the binder's own tracked array
			// before asking Slate to repaint (ADR-06 §B).
			RootItems = TreeBinder->GetRootItems();
			RequestTreeRefresh();
		},
		[this](const TSharedRef<FTheatreVmTreeItem>& Item, bool bExpandedFromBinding)
		{
			bool bShouldExpand = bExpandedFromBinding;
			if (!bShouldExpand)
			{
				if (const TSharedPtr<FTheatreUsdStageVm> LocalStorePin = GetStore())
				{
					if (const TheatreVm::FNodeSnapshot* Snapshot = LocalStorePin->FindNode(Item->Id))
					{
						// Default-expand-once for top-level items (immediate children of the
						// pseudo-root) — mirrors the legacy root row's default-expanded behavior
						// (the old RootWasExpanded, defaulting true).
						bShouldExpand = (Snapshot->Parent == LocalStorePin->GetRoot());
					}
				}
			}
			// bApplyingVmBatch makes this genuinely presentation-only (step-7 review F1):
			// SetItemExpansion fires OnExpansionChanged synchronously whenever the state
			// actually changes (STreeView::Private_SetItemExpansion), and this callback can
			// run nested inside the store's own OnBatch broadcast (live StoreReset/NodeAdded)
			// — the echo into Binding->SetExpanded would hit the VM's mid-broadcast mutation
			// trap (ADR-03 M1) on every ordinary stage attach. HandleExpansionChanged checks
			// the guard, so only explicit user toggles write into the binding.
			TGuardValue<bool> BatchGuard(bApplyingVmBatch, true);
			SetItemExpansion(Item, bShouldExpand);
		});

	// CreateBinding()'s OnBatch subscription only reports FUTURE batches (by design — a fresh
	// binding never replays store history, see TheatreVmBinding.h). Seed once from whatever the
	// store already holds right now (empty if no stage is attached yet) with a synthetic
	// StoreReset batch: the binder's own ApplyBatch(StoreReset) rebuilds unconditionally from
	// GetChildren/GetRootId, so this is exactly the bootstrap TheatreVmTreeBinder.h assumes a
	// real panel performs, and it runs OUTSIDE any store broadcast (bBroadcasting == false), so
	// it is safe to call from here even though the equivalent call from inside a live batch
	// would not be (see the SetItemExpansionFn comment above).
	TheatreVm::FBatch InitialBatch;
	InitialBatch.StageEpoch = LocalStore->GetStageEpoch();
	InitialBatch.Changes.AddDefaulted();	 // FChange defaults to EChangeType::StoreReset
	TreeBinder->ApplyBatch(InitialBatch);
	RootItems = TreeBinder->GetRootItems();

	StoreSelectionHandle = LocalStore->OnSelectionChanged().AddSP(SharedThis(this), &STheatreUsdStageTreeView::HandleStoreSelectionChanged);

	// Add UI Commands like Cut, Copy, Paste here. None are mapped yet: Duplicate/Delete still
	// route through the legacy FTheatreEditorModule::OnDuplicate/OnDelete path (TheatreEditor.cpp),
	// not through this list.
	UICommandList = MakeShared<FUICommandList>();
}

STheatreUsdStageTreeView::~STheatreUsdStageTreeView()
{
	if (const TSharedPtr<FTheatreUsdStageVm> LocalStore = GetStore())
	{
		LocalStore->OnSelectionChanged().Remove(StoreSelectionHandle);
	}
	HeaderRowWidget->ClearColumns();
}

TSharedPtr<FTheatreUsdStageVm> STheatreUsdStageTreeView::GetStore() const
{
	return Binding.IsValid() ? Binding->GetStore() : nullptr;
}

TSharedRef<ITableRow> STheatreUsdStageTreeView::OnGenerateRow(TSharedPtr<FTheatreVmTreeItem> InDisplayNode, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(FTheatreVmStageTreeRow, OwnerTable, InDisplayNode, TWeakPtr<FTheatreUsdStageVm>(GetStore()));
}

void STheatreUsdStageTreeView::OnGetChildren(TSharedPtr<FTheatreVmTreeItem> InParent, TArray<TSharedPtr<FTheatreVmTreeItem>>& OutChildren) const
{
	if (TreeBinder.IsValid())
	{
		TreeBinder->GetChildrenOf(InParent, OutChildren);
	}
}

void STheatreUsdStageTreeView::HandleSelectionChanged(TSharedPtr<FTheatreVmTreeItem> /*Item*/, ESelectInfo::Type /*SelectionType*/)
{
	// Our own application of a store-driven selection (HandleStoreSelectionChanged) sets this
	// guard around SetItemSelection — Slate's synchronous self-notify would otherwise mislabel
	// that echo as a fresh user click (engine-verified: SListView::SetItemSelection always calls
	// Private_SignalSelectionChanged, regardless of ESelectInfo::Type).
	if (bApplyingStoreSelection)
	{
		return;
	}

	const TSharedPtr<FTheatreUsdStageVm> LocalStore = GetStore();
	if (!LocalStore.IsValid())
	{
		return;
	}

	TArray<TheatreVm::FNodeId> Ids;
	for (const TSharedPtr<FTheatreVmTreeItem>& SelectedItem : GetSelectedItems())
	{
		if (SelectedItem.IsValid())
		{
			Ids.Add(SelectedItem->Id);
		}
	}

	LocalStore->SetSelection(Ids, ESelectionSource::User);
}

void STheatreUsdStageTreeView::HandleExpansionChanged(TSharedPtr<FTheatreVmTreeItem> Item, bool bExpanded)
{
	// Binder-driven SetItemExpansion echoes (default-expand, binding restore) must not write
	// back into the binding — see bApplyingVmBatch in the header (step-7 review F1). Only
	// genuine user toggles and the deferred reveal reach this write.
	if (bApplyingVmBatch)
	{
		return;
	}
	if (Binding.IsValid() && Item.IsValid())
	{
		Binding->SetExpanded(Item->Id, bExpanded);
	}
}

void STheatreUsdStageTreeView::HandleStoreSelectionChanged(const TArray<TheatreVm::FNodeId>& Ids, ESelectionSource Source)
{
	// ADR-06 §D: User is THIS widget's own outbound tag (HandleSelectionChanged, above) — a
	// notification carrying it is our own echo, already reflected natively by the click that
	// produced it. Every other source (ViewportSync, Programmatic, StorePrune) updates the
	// Slate selection to match.
	if (Source == ESelectionSource::User)
	{
		return;
	}

	TArray<TSharedPtr<FTheatreVmTreeItem>> ItemsToSelect;
	ItemsToSelect.Reserve(Ids.Num());
	if (TreeBinder.IsValid())
	{
		for (const TheatreVm::FNodeId Id : Ids)
		{
			if (const TSharedPtr<FTheatreVmTreeItem> Item = TreeBinder->FindItem(Id))
			{
				ItemsToSelect.Add(Item);
			}
		}
	}

	TGuardValue<bool> ApplyGuard(bApplyingStoreSelection, true);
	// Silent clear (no broadcast needed — nothing outside this widget listens to its own
	// OnSelectionChanged; the store already broadcast the authoritative selection to everyone).
	Private_ClearSelection();
	if (ItemsToSelect.Num() > 0)
	{
		SetItemSelection(ItemsToSelect, true);
		// Reveal deferred one tick (step-7 review F2): this handler runs inside the store's
		// selection broadcast, and revealing expands collapsed ancestors — a GENUINE per-view
		// expansion (it must persist in the binding, unlike the F1 echoes), so suppressing the
		// write is wrong and doing it here trips the mid-broadcast trap. Outside the broadcast
		// both the expansion write and RequestScrollIntoView are legal.
		RegisterActiveTimer(0.f,
			FWidgetActiveTimerDelegate::CreateSP(this, &STheatreUsdStageTreeView::RevealDeferred, ItemsToSelect.Last()->Id));
	}
}

EActiveTimerReturnType STheatreUsdStageTreeView::RevealDeferred(double /*InCurrentTime*/, float /*InDeltaTime*/, TheatreVm::FNodeId RevealId)
{
	if (TreeBinder.IsValid())
	{
		if (const TSharedPtr<FTheatreVmTreeItem> Item = TreeBinder->FindItem(RevealId))
		{
			ScrollItemIntoView(Item);
		}
	}
	return EActiveTimerReturnType::Stop;
}

void STheatreUsdStageTreeView::SetSelectedPrimPaths(const TArray<FString>& PrimPaths)
{
	const TSharedPtr<FTheatreUsdStageVm> LocalStore = GetStore();
	if (!LocalStore.IsValid())
	{
		return;
	}

	TArray<TheatreVm::FNodeId> Ids;
	Ids.Reserve(PrimPaths.Num());
	for (const FString& PrimPath : PrimPaths)
	{
		const TheatreVm::FNodeId Id = LocalStore->ResolveByPath(PrimPath);
		if (Id != TheatreVm::InvalidNodeId)
		{
			Ids.Add(Id);
		}
	}

	LocalStore->SetSelection(Ids, ESelectionSource::Programmatic);
}

TArray<FString> STheatreUsdStageTreeView::GetSelectedPrimPaths() const
{
	TArray<FString> Paths;
	if (const TSharedPtr<FTheatreUsdStageVm> LocalStore = GetStore())
	{
		const TArray<TheatreVm::FNodeId>& Selection = LocalStore->GetSelection();
		Paths.Reserve(Selection.Num());
		for (const TheatreVm::FNodeId Id : Selection)
		{
			if (const TheatreVm::FNodeSnapshot* Snapshot = LocalStore->FindNode(Id))
			{
				Paths.Add(Snapshot->Path);
			}
		}
	}
	return Paths;
}

FReply STheatreUsdStageTreeView::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (UICommandList->ProcessCommandBindings(InKeyEvent))
	{
		return FReply::Handled();
	}

	return STheatreUsdOutlinerTreeView::OnKeyDown(MyGeometry, InKeyEvent);
}

void STheatreUsdStageTreeView::ScrollItemIntoView(const TSharedPtr<FTheatreVmTreeItem>& TreeItem)
{
	if (!TreeItem.IsValid())
	{
		return;
	}

	const TSharedPtr<FTheatreUsdStageVm> LocalStore = GetStore();
	if (LocalStore.IsValid() && TreeBinder.IsValid())
	{
		TheatreVm::FNodeId ParentId = TheatreVm::InvalidNodeId;
		if (const TheatreVm::FNodeSnapshot* Snapshot = LocalStore->FindNode(TreeItem->Id))
		{
			ParentId = Snapshot->Parent;
		}
		while (ParentId != TheatreVm::InvalidNodeId && ParentId != LocalStore->GetRoot())
		{
			if (const TSharedPtr<FTheatreVmTreeItem> AncestorItem = TreeBinder->FindItem(ParentId))
			{
				SetItemExpansion(AncestorItem, true);
			}
			const TheatreVm::FNodeSnapshot* AncestorSnapshot = LocalStore->FindNode(ParentId);
			ParentId = AncestorSnapshot ? AncestorSnapshot->Parent : TheatreVm::InvalidNodeId;
		}
	}

	RequestScrollIntoView(TreeItem);
}

void STheatreUsdStageTreeView::OnTreeItemScrolledIntoView(TSharedPtr<FTheatreVmTreeItem> TreeItem, const TSharedPtr<ITableRow>& Widget)
{
	// Implemented mainly for rename in the main plugin (?)
}

void STheatreUsdStageTreeView::SetupColumns()
{
	HeaderRowWidget->ClearColumns();

	// AddColumn() (STheatreUsdOutlinerTreeView<ItemType>, off-limits to touch — TheatreUsdOutliner
	// module) also populates SharedData->Columns via FTheatreUsdTreeViewColumn — this row doesn't
	// use that indirection (see FTheatreVmStageTreeRow's comment), so columns are registered on
	// HeaderRowWidget directly instead.
	SHeaderRow::FColumn::FArguments VisibilityColumnArguments;
	VisibilityColumnArguments.ColumnId(TheatreUsdStageTreeViewColumns::Visibility).DefaultLabel(FText()).FixedWidth(24.f);
	HeaderRowWidget->AddColumn(VisibilityColumnArguments);

	SHeaderRow::FColumn::FArguments PrimNameColumnArguments;
	PrimNameColumnArguments.ColumnId(TheatreUsdStageTreeViewColumns::Prim).DefaultLabel(LOCTEXT("SceneObjects", "Scene Objects")).FillWidth(70.f);
	HeaderRowWidget->AddColumn(PrimNameColumnArguments);

	SHeaderRow::FColumn::FArguments PayloadColumnArguments;
	PayloadColumnArguments.ColumnId(TheatreUsdStageTreeViewColumns::Payload)
		.DefaultLabel(LOCTEXT("Payload", "P"))
		.FixedWidth(24.f)
		.HAlignHeader(HAlign_Center)
		.HAlignCell(HAlign_Center);
	HeaderRowWidget->AddColumn(PayloadColumnArguments);
}

void STheatreUsdStageTreeView::OnAddChildPrim()
{
	const TSharedPtr<FTheatreUsdStageVm> LocalStore = GetStore();
	if (!LocalStore.IsValid())
	{
		return;
	}

	const TArray<TheatreVm::FNodeId>& Selected = LocalStore->GetSelection();
	if (Selected.Num() > 0)
	{
		for (const TheatreVm::FNodeId ParentId : Selected)
		{
			// Notice-confirmed (R5), not optimistic: the pre-VM stub created an in-memory-only
			// row with no backing prim at all (never called DefinePrim) — this now dispatches
			// for real and the row appears once the define lands via the notice path (ADR-07).
			LocalStore->RequestDefinePrim(ParentId, TEXT("NewPrim"), FString(), {});
		}
	}
	else
	{
		LocalStore->RequestDefinePrim(LocalStore->GetRoot(), TEXT("NewPrim"), FString(), {});
	}
}

bool STheatreUsdStageTreeView::CanAddChildPrim() const
{
	const TSharedPtr<FTheatreUsdStageVm> LocalStore = GetStore();
	return LocalStore.IsValid() && LocalStore->GetSelection().Num() <= 1;
}

#endif

#undef LOCTEXT_NAMESPACE
