// Fill out your copyright notice in the Description page of Project Settings.


#include "TheatreUsdStageTreeView.h"

#include "FTheatreAppStyle.h"
#include "TheatreCameraConsoleModule.h"
#include "TheatreSceneViewLightLock.h"
#include "TheatreUsdOutlinerViewModels.h"
#include "TheatreUsdStageVm.h"

#include "Framework/Commands/UICommandList.h"
#include "Framework/Commands/GenericCommands.h"
#include "EditorViewportCommands.h"
#include "Editor.h"
#include "ITheatreViewportService.h"
#include "ScopedTransaction.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreSceneCamera.h"
#include "TheatreStatics.h"
#include "TheatreTagPalette.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/STimelineOutliner.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SSpacer.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/STheatreColourTagPicker.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreOutlineRow.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TheatreUsdStageTreeView"

#if USE_USD_SDK

// Row-presentation helpers, re-applied from the discarded styling commit (9089689) against the
// VM store's FNodeSnapshot instead of its original UE::FUsdPrim reads. Every one of these takes
// the store + a snapshot and derives everything it needs from those two — no USD, no pxr, no
// stage actor (see the class comment on STheatreUsdStageTreeView in the header).
namespace TheatreUsdStageTreeViewPrivate
{
	using TheatreVm::FNodeId;
	using TheatreVm::FNodeSnapshot;

	// Standard Theatre stage hierarchy (see plugin CLAUDE.md): /world/{scope}/{category}/...
	static const TArray<FString> CategoryFolderNames = {
		TEXT("chr"), TEXT("prp"), TEXT("fol"), TEXT("env"), TEXT("cameras"), TEXT("lightrig")
	};

	/**
	 * Category-folder test, ported as-is from 9089689: it matches on the node's OWN NAME ONLY —
	 * no depth check, no parent check, no path check.
	 *
	 * KNOWN LOOSENESS (faithful to upstream; recorded here so it is a known behaviour rather
	 * than a surprise): any prim anywhere on the stage that happens to be named e.g. "chr"
	 * qualifies, including one buried deep inside a payload. Such a row shows the child-count
	 * badge instead of the payload checkbox. Tightening this to "immediate child of a scope
	 * under /world" would diverge from the merged commit, so it is deliberately left loose.
	 */
	static bool IsCategoryFolder(const FNodeSnapshot* Snapshot)
	{
		return Snapshot != nullptr && CategoryFolderNames.Contains(Snapshot->Name.ToString());
	}

	/**
	 * Count of IMMEDIATE children that are transformable — one entry per placed asset. Stops at
	 * the category folder's direct children rather than descending: the same rule as
	 * STheatreOutliner::ComputePrimCount() (one per placed asset, not every Xformable prim
	 * nested inside a payload — a single character rig contributes dozens of joint transforms).
	 *
	 * DIVERGENCE FROM ComputePrimCount(): that walk is UNFILTERED (see its own comment — the
	 * legacy Child.IsA("Xformable") filter was dropped at migration step 6 as inexpressible on
	 * FNodeSnapshot), whereas this badge filters on the bIsXformable snapshot bit and so
	 * restores the legacy behaviour. The two therefore disagree by any non-transform prim placed
	 * directly in a category folder: the Outliner header's total subtitle can exceed the sum of
	 * the per-folder badges until ComputePrimCount() is switched onto the same bit.
	 *
	 * LAZY-MATERIALIZATION DEPENDENCY: this reads the store's MATERIALIZED children. Correct
	 * today only because the reconciler materializes every subtree eagerly and unconditionally
	 * (TheatreVmReconciler.cpp AddSubtree recurses into ReadChildren for every node; the binding
	 * materialization holds are refcount bookkeeping with no consumer yet — see
	 * FTheatreUsdStageSync::AddMaterializationHoldInternal). When AddSubtree starts gating on
	 * the hold union, a COLLAPSED folder's badge silently reads 0 — the identical prerequisite
	 * already recorded for ComputePrimCount() at TheatreOutliner.h. It must NOT be "fixed" by
	 * forcing materialization from here: this runs inside a paint-time TAttribute, and a store
	 * mutation driven by rendering violates ADR-03's reentrancy contract.
	 */
	static int32 GetCategoryFolderChildCount(const TSharedPtr<FTheatreUsdStageVm>& Store, FNodeId Id)
	{
		if (!Store.IsValid())
		{
			return 0;
		}

		TArray<FNodeId> ChildIds;
		Store->GetChildren(Id, ChildIds);

		int32 Count = 0;
		for (const FNodeId ChildId : ChildIds)
		{
			const FNodeSnapshot* ChildSnapshot = Store->FindNode(ChildId);
			if (ChildSnapshot != nullptr && ChildSnapshot->bIsXformable)
			{
				++Count;
			}
		}
		return Count;
	}

	/**
	 * Row icon. Classifies category folders (chr/env/prp/fol/lightrig — matched on the node's OWN
	 * name) and individual assets one level under a category folder (chr/fol/cameras/lightrig —
	 * matched on the PARENT's name). The cameras category folder has no group icon yet, individual
	 * assets under categories with no specific icon yet (prp/env), the stage/world/scope rows, and
	 * anything nested deeper than one level under a category folder fall through to the default
	 * pair: folder for a node with children, cube for a childless leaf.
	 */
	static const FSlateBrush* GetIconForNode(const TSharedPtr<FTheatreUsdStageVm>& Store, const FNodeSnapshot* Snapshot)
	{
		const ISlateStyle& Style = FTheatreAppStyle::Get();
		if (!Store.IsValid() || Snapshot == nullptr)
		{
			return Style.GetBrush("Theatre.Icons.FolderOpen");
		}

		const FString OwnName = Snapshot->Name.ToString();
		if (OwnName == TEXT("chr"))
		{
			return Style.GetBrush("Theatre.Icons.Actors");
		}
		if (OwnName == TEXT("env"))
		{
			return Style.GetBrush("Theatre.Icons.Environment");
		}
		if (OwnName == TEXT("prp"))
		{
			return Style.GetBrush("Theatre.Icons.Props");
		}
		if (OwnName == TEXT("fol"))
		{
			return Style.GetBrush("Theatre.Icons.Foliage");
		}
		if (OwnName == TEXT("lightrig"))
		{
			return Style.GetBrush("Theatre.Icons.Lights");
		}

		if (const FNodeSnapshot* ParentSnapshot = Store->FindNode(Snapshot->Parent))
		{
			const FString ParentName = ParentSnapshot->Name.ToString();
			if (ParentName == TEXT("chr"))
			{
				return Style.GetBrush("Theatre.Icons.Character");
			}
			if (ParentName == TEXT("fol"))
			{
				return Style.GetBrush("Theatre.Icons.FoliageLeaf");
			}
			if (ParentName == TEXT("cameras"))
			{
				return Style.GetBrush("Theatre.Icons.Camera");
			}
			if (ParentName == TEXT("lightrig"))
			{
				// Exact-TypeName match, narrowed from 9089689's polymorphic
				// UsdPrim.IsA(TEXT("DistantLight")) — a change ratified in the merge brief.
				// FNodeSnapshot carries the prim's own exact type only (ADR-03, frozen), so this
				// would NOT catch a schema DERIVED from DistantLight; such a prim falls through
				// to the point-light icon.
				if (Snapshot->TypeName == TEXT("DistantLight"))
				{
					return Style.GetBrush("Theatre.Icons.DirectionalLight");
				}
				if (Snapshot->TypeName == TEXT("DomeLight") || Snapshot->TypeName == TEXT("DomeLight_1"))
				{
					return Style.GetBrush("Theatre.Icons.DomeLight");
				}
				return Style.GetBrush("Theatre.Icons.PointLight");
			}
		}

		// Unclassified rows split on whether the prim can hold anything: a node with children reads
		// as a group and keeps the folder, a childless one is a leaf and gets the cube.
		TArray<FNodeId> ChildIds;
		Store->GetChildren(Snapshot->Id, ChildIds);
		return ChildIds.Num() > 0
			? Style.GetBrush("Theatre.Icons.FolderOpen")
			: Style.GetBrush("Theatre.Icons.Cube");
	}

	/**
	 * Icons are muted grey by default; the sun (directional light) is the one warm accent, and
	 * the only non-grey icon in the outliner. Two outcomes only.
	 */
	static FSlateColor GetIconColorForNode(const TSharedPtr<FTheatreUsdStageVm>& Store, const FNodeSnapshot* Snapshot)
	{
		const ISlateStyle& Style = FTheatreAppStyle::Get();
		if (Store.IsValid() && Snapshot != nullptr && Snapshot->TypeName == TEXT("DistantLight"))
		{
			// Same exact-vs-polymorphic narrowing as GetIconForNode's lightrig arm.
			if (const FNodeSnapshot* ParentSnapshot = Store->FindNode(Snapshot->Parent))
			{
				if (ParentSnapshot->Name.ToString() == TEXT("lightrig"))
				{
					return FSlateColor(Style.GetColor("Theatre.Colours.Warning"));
				}
			}
		}
		return FSlateColor(Style.GetColor("Theatre.Colours.TextSecondary"));
	}
}

// Row widget for the VM-backed tree. A SINGLE-column STableRow whose content is the shared
// STheatreOutlineRow (icon + label + trailing slot, TheatreSlateStyle). The pre-styling
// three-column SMultiColumnTableRow layout (Visibility/Prim/Payload registered on
// HeaderRowWidget) is gone: the "V"/"P" labels now live in the Outliner panel's sub-header strip
// (TheatreOutliner.cpp) and the eye/payload controls are re-homed into the outline row's Trailing
// slot as fixed-width columns (UE::TheatreOutlinerColumns).
//
// Everything snapshot-derived is a TAttribute lambda that pins the weak store and re-reads
// Store->FindNode(Item->Id) on each evaluation — nothing here caches presentation data across
// batches. That is mandatory rather than stylistic: FTheatreVmTreeBinder::ApplyBatch treats
// FieldsChanged and NodeRenamed as no-ops (it requests no refresh at all for a purely
// presentational batch), and on structural batches STreeView recycles row widgets whose item
// TSharedRef is unchanged — the binder deliberately keeps stable item pointers per FNodeId — so
// Construct does NOT re-fire for an already-materialized row. Any value read eagerly at
// construction time is therefore stale forever. FTheatreVmTreeItem itself deliberately holds
// nothing but structural identity (see TheatreVmTreeBinder.h).
//
// Two eagerly-read exceptions remain, both matching upstream (9089689). They are a KNOWN
// BEHAVIOUR GAP, not a safe optimisation. An earlier revision of this comment justified them
// with "own name, parent name and TypeName are effectively immutable per node ID" — that
// rationale is FALSE for the two names:
//   - Name is an explicitly signalled, mutable field (TheatreVm::ENodeField::Name,
//     TheatreVmTypes.h), and EChangeType::NodeRenamed is emitted straight from the notice path
//     (TheatreVmReconciler.cpp — both the same-parent rename arm and the pass-2 ordinal-matched
//     arm). That is independent of this module's RequestRename, which ships DISABLED (no
//     rename_prim atomic, RISK-4), so a rename driven from OUTSIDE the editor UI — a Python
//     atomic, the agent, another DCC writing the layer — arrives here with nothing in-editor
//     having initiated it.
//   - TypeName, by contrast, genuinely IS immutable per node ID: identity never survives a type
//     change, which the reconciler turns into an honest remove+add under a FRESH id (the
//     (parent, name, type) invariant, ADR-04; see DeltaCompareFields' own note on why TypeName
//     is excluded from the field diff). The row is therefore regenerated, so the eager reads
//     below are correct for the TypeName-keyed arms — and only for those.
//
// The two exceptions:
//   1. Icon/IconColor. STheatreOutlineRow's Icon is a SLATE_ARGUMENT(const FSlateBrush*), not a
//      SLATE_ATTRIBUTE, and its IconColor SLATE_ATTRIBUTE is .Get()-flattened inside the widget
//      at construction — so both are pinned when the row is built.
//   2. The payload-checkbox-vs-count-badge choice below (IsCategoryFolder), likewise keyed on
//      the node's own name and likewise decided once at construction.
// NET REAL BEHAVIOUR on a rename: the Label_Lambda re-resolves per paint, so THE LABEL DOES
// UPDATE — but the icon, the icon colour and the trailing-widget choice DO NOT. Renaming
// chr -> characters leaves the row showing the people icon and a child-count badge where a
// payload checkbox belongs; renaming foo -> chr never gains either. Descendants fare worse: each
// child's icon is keyed on its PARENT's name, and a rename records one change for the renamed
// node alone (descendants get path remaps, no per-node record) — and the binder no-ops the
// record either way.
//
// NOT FIXED HERE. The fix requires STheatreOutlineRow's Icon widened from SLATE_ARGUMENT to
// SLATE_ATTRIBUTE and its IconColor attribute actually forwarded instead of flattened. That
// widget lives in TheatreSlateStyle and is shared with the deliberately scope-frozen timeline
// and take rows, so widening it is out of scope for this change and stays a FOLLOW-UP — the same
// follow-up BuildVisibilityWidget's eager has-visibility-attr read defers to below.
// Direction for whoever picks it up: alongside the widening, drive the badge-vs-checkbox mutual
// exclusion from a Visibility_Lambda over a freshly re-resolved IsCategoryFolder(FindNode(Id)) on
// both widgets rather than choosing one at construction, using EVisibility::Hidden and NOT
// Collapsed so the "P" column keeps its width — the identical trick BuildPayloadWidget already
// documents below. Two wrinkles that direction glosses over: the "P" SBox takes a single child,
// so the two widgets need an SOverlay (or equivalent) to coexist; and the widening alone is
// insufficient, because STheatreOutlineRow only builds its icon slot AT ALL when the Icon
// argument is non-null at construction time.
//
// This row also replaces the pre-migration FTheatreUsdTreeViewColumn subclasses
// (FTheatreUsdStageNameColumn/PayloadColumn/VisibilityColumn): those cast their tree item to
// ITheatreUsdTreeViewItem (STheatreUsdTreeRow<ItemType>::GenerateWidgetForColumn, in
// TheatreUsdOutliner's — off-limits for this module to touch — TheatreUsdOutlinerTreeView.h),
// and FTheatreVmTreeItem does not derive from that interface. Rather than add an inheritance
// dependency to an off-limits header, this row bypasses that indirection entirely and builds
// its widgets directly; SetupColumns() below talks to HeaderRowWidget directly for the
// same reason (see the migration step 6 report for the full write-up of this choice).
class STheatreVmStageTreeRow : public STableRow<TSharedPtr<FTheatreVmTreeItem>>
{
public:
	SLATE_BEGIN_ARGS(STheatreVmStageTreeRow)
	{
	}
	SLATE_END_ARGS()

	void Construct(
		const FArguments& InArgs,
		const TSharedRef<STableViewBase>& OwnerTable,
		TSharedPtr<FTheatreVmTreeItem> InItem,
		TWeakPtr<FTheatreUsdStageVm> InStoreWeak)
	{
		using namespace TheatreUsdStageTreeViewPrivate;

		Item = InItem;
		StoreWeak = InStoreWeak;

		const TSharedPtr<FTheatreUsdStageVm> Store = StoreWeak.Pin();
		const FNodeSnapshot* Snapshot = (Store.IsValid() && Item.IsValid()) ? Store->FindNode(Item->Id) : nullptr;

		// Trailing controls sit in fixed-width columns matching the sub-header's "V"/"P" labels
		// (UE::TheatreOutlinerColumns, TheatreUsdStageTreeView.h) so they line up vertically down
		// every row: the eye under "V" and the payload checkbox under "P". Category folders have no
		// payload, so their "P" cell is empty - reserved, not removed, so the eye above and below it
		// stays in line. The middle column is an empty spacer matching the sub-header's gap between
		// the "V" and "P" labels.
		TSharedRef<SHorizontalBox> Trailing = SNew(SHorizontalBox);

		// Colour-tag chip (ADR 65). Slot-ness is decided once from the path, which is stable
		// (prims cannot be renamed in Theatre); the chip's colour itself is bound live.
		const bool bTaggable = Snapshot != nullptr && !FTheatreTagPalette::GetSlotKind(Snapshot->Path).IsEmpty();
		Trailing->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(UE::TheatreOutlinerColumns::TagColumnWidth)
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			[
				bTaggable
					? BuildTagChip(Snapshot->Path, OwnerTable)
					: TSharedRef<SWidget>(SNew(SSpacer).Size(FVector2D(UE::TheatreOutlinerColumns::TagColumnWidth, 1.f)))
			]
		];

		Trailing->AddSlot()
		.AutoWidth()
		[
			SNew(SBox)
			.WidthOverride(UE::TheatreOutlinerColumns::EyeColumnWidth)
			.HAlign(HAlign_Center)
			[
				BuildVisibilityWidget()
			]
		];

		Trailing->AddSlot()
		.AutoWidth()
		[
			SNew(SBox)
			.WidthOverride(UE::TheatreOutlinerColumns::CountColumnWidth)
		];

		Trailing->AddSlot()
		.AutoWidth()
		[
			SNew(SBox)
			.WidthOverride(UE::TheatreOutlinerColumns::PayloadColumnWidth)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				IsCategoryFolder(Snapshot)
					? SNullWidget::NullWidget
					: BuildPayloadWidget()
			]
		];

		// Camera-console launcher, gated on bIsCamera - eagerly read at construction like the
		// icon/IsCategoryFolder branch above, which is safe for the same reason documented on
		// those (TypeName, and by extension bIsCamera, is immutable per node ID under ADR-04: a
		// prim gaining/losing the Camera schema is an honest remove+add under a fresh ID, so this
		// row is regenerated rather than mutated in place). Snapshot->Path is likewise captured
		// BY VALUE into the OnClicked binding below (matching the OnClicked(this, &Method, Args...)
		// pattern neighbouring rows use, e.g. STimelineOutliner::MakeCameraActive/Prim) rather than
		// re-read live - a rename between construction and click is stale here, same caveat as
		// every other captured-by-value path/prim string bound at construction in this class.
		// Not on the scene camera / cameras scope: the console pilots and moves its camera.
		if (Snapshot != nullptr && Snapshot->bIsCamera && !TheatreSceneCamera::IsProtectedPrimPath(Snapshot->Path))
		{
			Trailing->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STheatreIconButton)
				.bFlat(true)
				.Width(24.f)
				.Height(24.f)
				.IconSize(16.f)
				.CornerRadius(6.f)
				.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Camera"))
				.ToolTipText(LOCTEXT("OpenCameraConsole", "Open Camera Console"))
				.OnClicked(this, &STheatreVmStageTreeRow::OnOpenCameraConsole, Snapshot->Path)
			];
		}

		TWeakPtr<FTheatreUsdStageVm> WeakStore = StoreWeak;
		TSharedPtr<FTheatreVmTreeItem> RowItem = Item;

		STableRow<TSharedPtr<FTheatreVmTreeItem>>::Construct(
			STableRow<TSharedPtr<FTheatreVmTreeItem>>::FArguments()
			.Style(&FTheatreAppStyle::Get().GetWidgetStyle<FTableRowStyle>("Theatre.TableRow"))
			// STableRow::ConstructChildren already adds its own SExpanderArrow + indentation for
			// TreeView-mode rows (see STableRow.h), so Content() here must be just the row's own
			// widgets - adding another SExpanderArrow on top produces two arrows.
			.Content()
			[
				SNew(STheatreOutlineRow)
				.Icon(GetIconForNode(Store, Snapshot))
				.IconColor(GetIconColorForNode(Store, Snapshot))
				.Label_Lambda(
					[WeakStore, RowItem]() -> FText
					{
						if (const TSharedPtr<FTheatreUsdStageVm> PinnedStore = WeakStore.Pin())
						{
							if (RowItem.IsValid())
							{
								if (const FNodeSnapshot* RowSnapshot = PinnedStore->FindNode(RowItem->Id))
								{
									const FText Name = FText::FromName(RowSnapshot->Name);
									if (!IsCategoryFolder(RowSnapshot))
									{
										return Name;
									}

									// One text block carries both, so the count cannot take a colour
									// of its own - the parentheses are what separate it from the name.
									return FText::Format(
										NSLOCTEXT("TheatreOutliner", "CategoryFolderLabelWithCount", "{0} ({1})"),
										Name,
										FText::AsNumber(GetCategoryFolderChildCount(PinnedStore, RowItem->Id)));
								}
							}
						}
						return FText::GetEmpty();
					})
				.Trailing()
				[
					Trailing
				]
			],
			OwnerTable);

		// Scene camera / `cameras` scope: shown, but not selectable (the store drops it and
		// HandleSelectionChanged un-highlights it). Dimmed + tooltip so the dead click is explained.
		if (Snapshot != nullptr && TheatreSceneCamera::IsProtectedPrimPath(Snapshot->Path))
		{
			SetToolTipText(LOCTEXT("SceneCameraNotSelectable", "Scene camera - managed by Theatre, not selectable"));
			SetRenderOpacity(0.55f);
		}
	}

private:
	/** Standalone child-count text for category-folder rows, styled as its own muted column cell. */
	TSharedRef<STextBlock> BuildCountBadgeWidget() const
	{
		TWeakPtr<FTheatreUsdStageVm> WeakStore = StoreWeak;
		TSharedPtr<FTheatreVmTreeItem> RowItem = Item;
		// NOT named "Style": this method lives on the STableRow subclass, whose base declares a
		// member `const FTableRowStyle* Style`. A local named Style shadows it, and C4458 is an
		// ERROR here — it only surfaces when adaptive-unity pulls this file out of the unity blob
		// (i.e. on any edit to it), so the shadow sat latent until then.
		const ISlateStyle& AppStyle = FTheatreAppStyle::Get();

		return SNew(STextBlock)
			// Live, unlike 9089689's eagerly-computed FText::AsNumber: under MVVM neither FieldsChanged
			// nor a child add/remove regenerates an already-materialized parent row widget (the tree
			// binder no-ops FieldsChanged and STreeView recycles rows with stable item pointers), so an
			// eager count would never update. Bound so the badge tracks the store.
			.Text_Lambda(
				[WeakStore, RowItem]() -> FText
				{
					if (const TSharedPtr<FTheatreUsdStageVm> Store = WeakStore.Pin())
					{
						if (RowItem.IsValid())
						{
							return FText::AsNumber(
								TheatreUsdStageTreeViewPrivate::GetCategoryFolderChildCount(Store, RowItem->Id));
						}
					}
					return FText::GetEmpty();
				})
			.Font(AppStyle.GetFontStyle("Theatre.Font.Body"))
			.ColorAndOpacity(FSlateColor(AppStyle.GetColor("Theatre.Colours.TextSecondary")));
	}

	// Deliberately the engine SCheckBox, not a themed icon toggle — there's no Theatre icon pair
	// for payload loaded/unloaded state yet, so this keeps the exact control the old Payload
	// column used rather than approximating one.
	TSharedRef<SWidget> BuildPayloadWidget() const
	{
		TWeakPtr<FTheatreUsdStageVm> WeakStore = StoreWeak;
		TSharedPtr<FTheatreVmTreeItem> RowItem = Item;
		return SNew(SCheckBox)
			// Hidden, not Collapsed: a Collapsed child zeroes the wrapping SBox width
			// (SBox::ComputeDesiredSize returns ZeroVector and ignores WidthOverride entirely when
			// its child is Collapsed — engine-verified, SBox.cpp). Collapsing here would give every
			// payload-less prim row a 0-width "P" column and shift its eye out of alignment with
			// the category-folder rows and the sub-header's "V" label.
			.Visibility_Lambda(
				[WeakStore, RowItem]() -> EVisibility
				{
					if (const TSharedPtr<FTheatreUsdStageVm> Store = WeakStore.Pin())
					{
						if (RowItem.IsValid())
						{
							if (const TheatreVm::FNodeSnapshot* Snapshot = Store->FindNode(RowItem->Id))
							{
								return Snapshot->bHasAuthoredPayloads ? EVisibility::Visible : EVisibility::Hidden;
							}
						}
					}
					return EVisibility::Hidden;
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

		// PRE-EXISTING eager read, kept for parity: unlike everything else in this row, the
		// has-visibility-attr early-out below is evaluated once at construction rather than bound,
		// so a prim that gains or loses UsdGeomImageable after its row materialized keeps whichever
		// branch it was built with. 9089689 does exactly the same, so this is deliberate parity and
		// NOT fixed here; noted as a follow-up alongside the Icon attribute widening.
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
								// Scene view writes to master, and what it shows comes from the clips: a light's
								// visibility toggled here would be saved yet not show (FTheatreSceneViewLightLock).
								if (FTheatreSceneViewLightLock::IsSceneView()
									&& FTheatreSceneViewLightLock::IsLightRigPathOrAncestor(Snapshot->Path))
								{
									FTheatreSceneViewLightLock::NotifyBlocked();
									return FReply::Handled();
								}

								// A camera belonging to the currently loaded shot is not an
								// independently-toggleable prim: the Shot Timeline's own eye icon
								// already ties its visibility to the shot's single "active camera"
								// invariant (STimelineOutliner::ActivateCameraForShot). Route through
								// the SAME write here instead of the raw flip below, otherwise this
								// icon (driven by real bComputedVisible) and the Timeline's eye icon
								// (driven by Shot->GetActiveCamera() == Prim) diverge the moment
								// either one writes without the other.
								if (Snapshot->bIsCamera)
								{
									UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
									UTheatreShots* CurrentShot = TSS ? TSS->GetCurrentShot() : nullptr;
									if (CurrentShot && CurrentShot->ShotPrims.Contains(Snapshot->Path))
									{
										STimelineOutliner::ActivateCameraForShot(CurrentShot, Snapshot->Path);
										return FReply::Handled();
									}

									// Shot Design but no shot loaded yet (or this camera isn't in it):
									// nothing to make it "the active camera" OF, so just show what it
									// sees, wherever the timeline scrub already has the stage's time.
									if (!CurrentShot && UTheatreStatics::IsShotDesignMode())
									{
										STimelineOutliner::PilotCameraByPrimPath(Snapshot->Path);
										return FReply::Handled();
									}
								}

								// Read out BEFORE the transaction opens: SetVisibility rewrites snapshots
								// and broadcasts synchronously, so Snapshot must not be read across it.
								const FName PrimName = Snapshot->Name;
								const bool bNewVisible = !Snapshot->bComputedVisible;

								// UNDO RESTORED (parity with 9089689, which wrapped the equivalent
								// FTheatreUsdPrimViewModel::ToggleVisibility in this same transaction; the
								// wrapper was lost when this row was re-authored against the VM snapshot).
								// This works even though the panel never touches USD: SetVisibility authors
								// via MakeVisible/MakeInvisible in the sync layer, and the USD stage actor's
								// UUsdTransactor records edits from ANY writer to the stage's layers — it is
								// driven by a TfNotice registration on UsdNotice::ObjectsChanged
								// (FUsdListenerImpl::Register), not by stage-actor entry points.
								// UUsdTransactor::Update early-returns on !GUndo, so with no transaction
								// open here the edit is silently dropped from the undo buffer. Two
								// preconditions, both currently held: SetVisibility authors synchronously
								// (direct C++, no Python hop — notices land before it returns), and nothing
								// on that path calls FScopedBlockNotices (ADR-07 forbids it).
								FScopedTransaction Transaction(FText::Format(
									LOCTEXT("VisibilityTransaction", "Toggle Visibility of prim '{0}'"),
									FText::FromName(PrimName)));

								if (!Store->SetVisibility(RowItem->Id, bNewVisible))
								{
									// Refused/no-op (store not Live, node gone, no attached stage): nothing
									// was authored, so no notice fired and the transactor recorded nothing.
									// Cancel instead of leaving an empty entry on the undo stack.
									Transaction.Cancel();
								}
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

	/**
	 * The colour a row currently shows: the composed snapshot's tag, if the palette knows it. Evaluated by the chip's
	 * attribute lambdas every frame, so it returns a pointer into the palette and allocates nothing.
	 */
	static const FTheatreTagColour* GetLiveTagColour(const TWeakPtr<FTheatreUsdStageVm>& WeakStore, const TSharedPtr<FTheatreVmTreeItem>& RowItem)
	{
		if (const TSharedPtr<FTheatreUsdStageVm> Store = WeakStore.Pin())
		{
			if (RowItem.IsValid())
			{
				if (const TheatreVm::FNodeSnapshot* Snapshot = Store->FindNode(RowItem->Id))
				{
					return Snapshot->TagColor.IsEmpty() ? nullptr : FTheatreTagPalette::Get().Find(Snapshot->TagColor);
				}
			}
		}
		return nullptr;
	}

	/**
	 * Colour chip + picker popup (ADR 65). The chip shows the tag colour (or "+ tag"); clicking it
	 * opens the grid for this slot's kind. Picking or clearing goes through the store
	 * (RequestSetTagColor -> primlib.set_tag_color) and the chip updates when USD confirms.
	 */
	TSharedRef<SWidget> BuildTagChip(const FString& SlotPath, const TSharedRef<STableViewBase>& OwnerTable)
	{
		static const FSlateRoundedBoxBrush ChipBrush(FLinearColor::White, 4.f);
		const ISlateStyle& AppStyle = FTheatreAppStyle::Get();
		const FString Kind = FTheatreTagPalette::GetSlotKind(SlotPath);

		TWeakPtr<FTheatreUsdStageVm> WeakStore = StoreWeak;
		TSharedPtr<FTheatreVmTreeItem> RowItem = Item;

		// Swatches for this slot's kind only — a prop can never be given a character colour.
		TArray<FTheatreColourTagSwatch> Swatches;
		for (const FTheatreTagColour* Colour : FTheatreTagPalette::Get().GetColours(Kind))
		{
			Swatches.Add({ Colour->Key, FText::FromString(Colour->Name), Colour->Linear });
		}
		FText Title = LOCTEXT("TagTitleChr", "Character colour");
		FText KindLabel = LOCTEXT("TagKindChr", "chr/  warm");
		if (Kind == TEXT("prp"))
		{
			Title = LOCTEXT("TagTitlePrp", "Prop colour");
			KindLabel = LOCTEXT("TagKindPrp", "prp/  cool");
		}
		else if (Kind == TEXT("env"))
		{
			Title = LOCTEXT("TagTitleEnv", "Environment colour");
			KindLabel = LOCTEXT("TagKindEnv", "env/  earth");
		}

		// Hosted in the current window with no menu background: the picker draws its own rounded
		// card, and a separate menu window would put Unreal's square menu backdrop behind it.
		TSharedRef<SMenuAnchor> Anchor = SNew(SMenuAnchor)
			.Placement(MenuPlacement_MenuRight)
			.Method(EPopupMethod::UseCurrentWindow)
			.ShowMenuBackground(false);
		TWeakPtr<SMenuAnchor> WeakAnchor = Anchor;
		TWeakPtr<STableViewBase> WeakTable = OwnerTable;

		const auto SetTag = [WeakStore, RowItem, WeakAnchor](const FString& Key)
		{
			if (const TSharedPtr<SMenuAnchor> PinnedAnchor = WeakAnchor.Pin())
			{
				PinnedAnchor->SetIsOpen(false);
			}
			if (const TSharedPtr<FTheatreUsdStageVm> Store = WeakStore.Pin())
			{
				if (RowItem.IsValid())
				{
					// Routed through the store, never USD from the panel; the chip follows the
					// confirming notice, so a refused write simply leaves it unchanged.
					Store->RequestSetTagColor(RowItem->Id, Key);
				}
			}
		};

		// The menu opens right of the chip; this invisible lead-in pushes the card out past the
		// Outliner's right edge (tree edge + the overlay card's margin), so it never covers the rows.
		constexpr float GapPastOutliner = 30.f;
		Anchor->SetMenuContent(
			SNew(SBox)
			.Visibility(EVisibility::SelfHitTestInvisible)
			.Padding_Lambda([WeakTable, WeakAnchor]() -> FMargin
			{
				const TSharedPtr<STableViewBase> Table = WeakTable.Pin();
				const TSharedPtr<SMenuAnchor> PinnedAnchor = WeakAnchor.Pin();
				if (!Table.IsValid() || !PinnedAnchor.IsValid())
				{
					return FMargin(GapPastOutliner, 0.f, 0.f, 0.f);
				}
				const FGeometry& TableGeometry = Table->GetTickSpaceGeometry();
				const FGeometry& AnchorGeometry = PinnedAnchor->GetTickSpaceGeometry();
				const float TableRight = TableGeometry.GetAbsolutePositionAtCoordinates(FVector2D(1.f, 0.f)).X;
				const float AnchorRight = AnchorGeometry.GetAbsolutePositionAtCoordinates(FVector2D(1.f, 0.f)).X;
				const float Scale = FMath::Max(AnchorGeometry.Scale, KINDA_SMALL_NUMBER);
				return FMargin(FMath::Max(0.f, (TableRight - AnchorRight) / Scale) + GapPastOutliner, 0.f, 0.f, 0.f);
			})
			[
			SNew(STheatreColourTagPicker)
			.Title(Title)
			.KindLabel(KindLabel)
			.Swatches(Swatches)
			.SelectedKey_Lambda([WeakStore, RowItem]()
			{
				const FTheatreTagColour* Colour = GetLiveTagColour(WeakStore, RowItem);
				return Colour ? Colour->Key : FString();
			})
			.OnPicked_Lambda([SetTag](const FString& Key) { SetTag(Key); })
			.OnCleared_Lambda([SetTag]() { SetTag(FString()); })
			.OnClosed_Lambda([WeakAnchor]()
			{
				if (const TSharedPtr<SMenuAnchor> PinnedAnchor = WeakAnchor.Pin())
				{
					PinnedAnchor->SetIsOpen(false);
				}
			})
			]);

		Anchor->SetContent(
			SNew(SButton)
			.ButtonStyle(&AppStyle, "Theatre.Button.NoBorder")
			.ContentPadding(FMargin(0.f))
			.IsFocusable(false)
			.ToolTipText_Lambda([WeakStore, RowItem]() -> FText
			{
				const FTheatreTagColour* Colour = GetLiveTagColour(WeakStore, RowItem);
				return Colour
					? FText::Format(LOCTEXT("TagChipTip", "Colour tag: {0} ({1}). Click to change."), FText::FromString(Colour->Name), FText::FromString(Colour->Key))
					: LOCTEXT("TagChipTipNone", "No colour tag. Click to assign one.");
			})
			.OnClicked_Lambda([WeakAnchor]()
			{
				if (const TSharedPtr<SMenuAnchor> PinnedAnchor = WeakAnchor.Pin())
				{
					PinnedAnchor->SetIsOpen(!PinnedAnchor->IsOpen());
				}
				return FReply::Handled();
			})
			[
				SNew(SBox)
				.WidthOverride(36.f)
				.HeightOverride(14.f)
				[
					SNew(SBorder)
					.BorderImage(&ChipBrush)
					.Padding(FMargin(0.f))
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					.BorderBackgroundColor_Lambda([WeakStore, RowItem]() -> FSlateColor
					{
						const FTheatreTagColour* Colour = GetLiveTagColour(WeakStore, RowItem);
						return Colour ? FSlateColor(Colour->Linear) : FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"));
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("TagChipEmpty", "+ tag"))
						.Font(AppStyle.GetFontStyle("Theatre.Font.Small"))
						.ColorAndOpacity(FSlateColor(AppStyle.GetColor("Theatre.Colours.TextSecondary")))
						.Visibility_Lambda([WeakStore, RowItem]()
						{
							return GetLiveTagColour(WeakStore, RowItem) ? EVisibility::Collapsed : EVisibility::HitTestInvisible;
						})
					]
				]
			]);

		return Anchor;
	}

	// Opens the external camera-console panel for this row's prim. The ONLY thing this row knows
	// about the camera console is this single public entry point + a path string - no USD, no
	// pxr, no reach into TheatreCameraConsole internals, matching every other cross-module call
	// this row already makes (Store->Set*, ITheatreViewportService) per CLAUDE.md's "outliner
	// panels never touch USD directly" rule.
	FReply OnOpenCameraConsole(FString PrimPath) const
	{
		if (TheatreSceneCamera::RefuseProtectedPrimPath(PrimPath, TEXT("open the Camera Console")))
		{
			return FReply::Handled();
		}

		// Per explicit user request: opening a camera's console from this outliner is also a
		// declaration that THIS is the camera being worked on -- same activate/visibility/select/
		// pilot treatment this row's own eye icon gives a shot camera (BuildVisibilityWidget,
		// above), applied here too before the console opens.
		UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		UTheatreShots* CurrentShot = TSS ? TSS->GetCurrentShot() : nullptr;
		if (CurrentShot && CurrentShot->ShotPrims.Contains(PrimPath))
		{
			STimelineOutliner::ActivateCameraForShot(CurrentShot, PrimPath);
		}

		FTheatreCameraConsoleModule::Get().OpenConsoleForCamera(PrimPath);
		return FReply::Handled();
	}

	TSharedPtr<FTheatreVmTreeItem> Item;
	TWeakPtr<FTheatreUsdStageVm> StoreWeak;
};


void STheatreUsdStageTreeView::Construct(const FArguments& InArgs)
{
	STheatreUsdOutlinerTreeView::Construct(STheatreUsdOutlinerTreeView::FArguments());

	// Set here rather than passed through the base template's FArguments: TheatreUsdOutliner does not
	// depend on TheatreSlateStyle, and that Construct is off-limits to touch. Without this the tree
	// keeps the editor's default "TreeView" background (FStyleColors::Recessed, a neutral #1A1A1A) as
	// the Outliner's body fill.
	SetStyle(&FTheatreAppStyle::Get().GetWidgetStyle<FTableViewStyle>("Theatre.TreeView"));

	// Hidden, not Collapsed, when the scrollbar isn't needed: reserves its fixed-width gutter
	// so rows stay aligned with the sub-header's V/P column labels regardless of whether the
	// list is currently scrollable.
	if (ScrollBar.IsValid())
	{
		ScrollBar->SetScrollbarDisabledVisibility(EVisibility::Hidden);
	}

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

	UICommandList = MakeShared<FUICommandList>();

	// F -> frame the selected prims in the viewport.
	//
	// Ctrl+D (duplicate) is deliberately NOT bound here. A command list only fires while ITS widget has
	// focus, so an Outliner binding did nothing after a viewport click - the key never reached the tree.
	// Duplicate is registered as a GLOBAL shortcut on the chip dock instead (see
	// FTheatreEditorModule::RegisterGlobalShortcuts), which sees keys bubbling from either.
	//
	// Goes through the viewport-service bus rather than any local bounds math, so the Outliner and the
	// viewport share one focus implementation.
	//
	// F needs binding HERE because the Outliner card is a chip-dock panel - a SIBLING of the viewport in
	// the dock's overlay, not a child of it (unlike the toolbar / mode switch, which use
	// AddViewportOverlay). SEditorViewport binds F on its OWN command list, which only sees keys that
	// reach the viewport widget, so an F pressed with Outliner focus bubbles past the viewport entirely
	// and does nothing. Binding the same command here gives the Outliner its own route to the same
	// behaviour, rather than trying to forward keys across the widget tree.
	UICommandList->MapAction(
		FEditorViewportCommands::Get().FocusViewportToSelection,
		FExecuteAction::CreateSP(this, &STheatreUsdStageTreeView::OnFocusSelectionInViewport),
		FCanExecuteAction::CreateSP(this, &STheatreUsdStageTreeView::HasSelection));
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
	return SNew(STheatreVmStageTreeRow, OwnerTable, InDisplayNode, TWeakPtr<FTheatreUsdStageVm>(GetStore()));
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
	TArray<TSharedPtr<FTheatreVmTreeItem>> ProtectedItems;
	for (const TSharedPtr<FTheatreVmTreeItem>& SelectedItem : GetSelectedItems())
	{
		if (SelectedItem.IsValid())
		{
			const TheatreVm::FNodeSnapshot* Snapshot = LocalStore->FindNode(SelectedItem->Id);
			if (Snapshot && TheatreSceneCamera::IsProtectedPrimPath(Snapshot->Path))
			{
				ProtectedItems.Add(SelectedItem);
				continue;
			}
			Ids.Add(SelectedItem->Id);
		}
	}

	// The store would drop a protected row anyway, but Slate has already highlighted it, and a store
	// no-op broadcasts nothing to take the highlight back. Un-highlight it here (silently).
	if (ProtectedItems.Num() > 0)
	{
		if (Ids.Num() == 0)
		{
			// A plain click on a protected row replaced Slate's selection with just that row. "Does
			// nothing" means the previous selection survives: put the store's selection back.
			HandleStoreSelectionChanged(LocalStore->GetSelection(), ESelectionSource::Programmatic);
			return;
		}
		TGuardValue<bool> ApplyGuard(bApplyingStoreSelection, true);
		SetItemSelection(ProtectedItems, false, ESelectInfo::Direct);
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

bool STheatreUsdStageTreeView::HasSelection() const
{
	const TSharedPtr<FTheatreUsdStageVm> LocalStore = GetStore();
	return LocalStore.IsValid() && LocalStore->GetSelection().Num() > 0;
}

void STheatreUsdStageTreeView::OnFocusSelectionInViewport()
{
	// Delegates to the viewport's OWN focus logic through the bus rather than computing a box here:
	// STheatreViewport::OnFocusViewportToSelection already unions the whole attachment subtree of the
	// selection (USD prims carry their geometry on descendant components, so a shallow bounds query
	// returns an empty box), and duplicating that here would be a second implementation to keep correct.
	//
	// It reads GEditor's actor/component selection, which the Outliner has already pushed to by this
	// point - HandleStoreSelectionChanged calls SelectGeneratedComponentsAndActors on any non-ViewportSync
	// selection change. So by the time F fires, the editor selection matches the tree selection.
	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		ViewportService->FocusViewportOnSelection();
	}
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
	// No columns at all: STheatreVmStageTreeRow is a single-column STableRow now, and the "V"/"P"
	// labels the old Visibility/Payload header columns carried live in the Outliner panel's
	// sub-header strip instead (TheatreOutliner.cpp, UE::TheatreOutlinerColumns). The base
	// template unconditionally builds HeaderRowWidget and hands it to STreeView, so it is
	// collapsed rather than left unbuilt.
	HeaderRowWidget->ClearColumns();
	HeaderRowWidget->SetVisibility(EVisibility::Collapsed);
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
