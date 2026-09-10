// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 28/10/2025


#include "Widgets/STheatreAssetLibrary.h"
#include "CoreMinimal.h"
#include "Editor.h"
#include "Widgets/STheatreAssetItem.h"
#include "Widgets/STheatreHeader.h"
#include "Widgets/STheatreToggleSwitch.h"
#include "Widgets/STheatreIconToggleButton.h"
#include "Widgets/STheatreIconButton.h"
#include "FTheatreAppStyle.h"
#include "ITheatreViewportService.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include <TheatreAssetLibrarySubsystem.h>
// Explicit rather than leaning on TheatreAssetLibrarySubsystem.h's include: this file names
// FTheatreBlockoutKit::CategoryName() directly, in the chip filter and in DefaultCategoryForScope.
#include "TheatreBlockoutKit.h"
#include <Widgets/Views/STileView.h>
#include "AssetLibraryDragDropHelpers.h"
#include <ImageUtils.h>
#include <TheatreAssetLibrarySettings.h>
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Text/STextBlock.h"
#include "ToolMenus.h"
#include "Engine/Texture2D.h"
#include "TheatreStatics.h"

#define LOCTEXT_NAMESPACE "TheatreAssetLibrary"


namespace
{
	/**
	 * Target tile width in Slate units - the ONE knob for the whole grid. Tiles render within a few
	 * percent of this; the exact width is derived per layout pass so a row always divides the panel
	 * evenly (see SAssetTileView::GetResponsiveTileWidth).
	 */
	constexpr float AssetTileIdealWidth = 120.f;

	/**
	 * Tile aspect (height/width), preserved as the derived width flexes so tiles never distort.
	 * Tall enough that the thumbnail plate stays roughly square once the tile's two-line label block
	 * has taken its height.
	 */
	constexpr float AssetTileAspect = 1.35f;

	/** Category chip chrome. Squarer than the default pill so the chips read as tabs. */
	constexpr float ChipCornerRadius = 8.f;
	const FMargin ChipContentPadding(14.f, 4.f);

	// Header right-hand controls. Mirrors the Hide button STheatreHeader builds beside them, so the
	// cluster is uniform; kept here because STheatreHeader owns Hide's copy of these numbers.
	constexpr float RightControlCornerRadius = 6.f;
	constexpr float RightControlIconSize = 14.f;
	const FMargin RightControlPadding(10.f, 4.f);

	/**
	 * Blockout tag field width. Fixed rather than a fraction of the header like the search box
	 * beside it: the two share one right-hand cluster, and a second proportional box would keep
	 * squeezing the search field as the panel narrows.
	 */
	constexpr float BlockoutTagBoxWidth = 150.f;

	/**
	 * Chrome for the blockout tag field, matched to the "Theatre.SearchBox" text-box style so the
	 * two controls read as one cluster. Built here rather than registered in FTheatreAppStyle
	 * because SEditableTextBox::FArguments::Style takes a raw pointer and this is the only consumer;
	 * a function-local static gives it a stable address for the widget's lifetime.
	 */
	const FEditableTextBoxStyle& GetBlockoutTagBoxStyle()
	{
		static const FEditableTextBoxStyle Style = FTheatreAppStyle::MakeRoundedInputStyle(
			FTheatreAppStyle::Get().GetColor("Theatre.Colours.InputDefault"),
			8.f,
			FMargin(8.f, 4.f));
		return Style;
	}
}

/*
 *Tile view class for the asset library
 */
class SAssetTileView : public STileView<TSharedPtr<FTheatreAsset>>
{
public:
	virtual bool SupportsKeyboardFocus() const override { return true; }

	/**
	 * RESPONSIVE tile width: choose the column count closest to AssetTileIdealWidth, then divide the
	 * panel exactly by it, so every row fills the full width instead of leaving a remainder. Tile size
	 * varies by a few percent between displays; the column count still follows available width.
	 *
	 * Reads PanelGeometryLastTick (the ITEM PANEL, protected on STableViewBase - which is why this has
	 * to live on a subclass) rather than this widget's own geometry: that is the exact rectangle
	 * GetNumItemsPerLine divides, so it already excludes the scrollbar and there is no allowance to
	 * guess at. Guessing was the alternative, and it would silently drop a column whenever the guess
	 * was low.
	 */
	float GetResponsiveTileWidth() const
	{
		const float Available = PanelGeometryLastTick.GetLocalSize().X;

		// Before the first tick, or too narrow to fit even one ideal tile: fall back to the ideal so the
		// grid is never built against a zero width.
		if (Available < AssetTileIdealWidth)
		{
			return AssetTileIdealWidth;
		}

		const int32 Columns = FMath::Max(1, FMath::RoundToInt(Available / AssetTileIdealWidth));

		// FLOOR, not the raw quotient: GetNumItemsPerLine does FloorToInt(Available / ItemWidth), so a
		// width even a hair above Available/Columns fits one FEWER column and reintroduces exactly the
		// dead margin this is meant to remove. Flooring leaves at most (Columns - 1) sub-unit slack,
		// which ItemAlignment spreads invisibly between tiles.
		return FMath::FloorToFloat(Available / Columns);
	}

	/** Height derived from the responsive width so the tile keeps its authored proportions. */
	float GetResponsiveTileHeight() const
	{
		return FMath::FloorToFloat(GetResponsiveTileWidth() * AssetTileAspect);
	}
};

STheatreAssetLibrary::~STheatreAssetLibrary()
{
	//texture resources are added to root. Clear that when closing asset library so they don't persist in memory
	ClearTextureResources();
	
	CurrentAssetViewSource.Empty();
	CurrentAssets.Empty();
}

void STheatreAssetLibrary::Construct(const FArguments& Args)
{
	UTheatreAssetLibrarySubsystem* SS = GEditor->GetEditorSubsystem<UTheatreAssetLibrarySubsystem>();

	if (SS)
	{
		SS->GetOnAssetsListUpdated().BindRaw(this, &STheatreAssetLibrary::OnAssetListUpdated);
	}
	
	AssetTileView = CreateAssetTileView();

	ChildSlot
		[
			SNew(SVerticalBox)
				+SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f)
				[
					SNew(STheatreHeader)
					.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.AssetLibrary"))
					.Title(LOCTEXT("AssetLibraryTitle", "Asset Library"))
					.Subtitle_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("%d assets"), CurrentAssets.Num())); })
					.LeftExtra()
					[
						SNew(SBox)
						.Padding(10.f, 0.f, 0.f, 0.f)
						[
							SNew(STheatreToggleSwitch)
							.SegmentWidth(140.f)
							.Height(32.f)
							.LeftLabel(LOCTEXT("ProjectAssetsSectionTitle", "Project Assets"))
							// Was "Global Assets", which selected an asset list that was never
							// populated; global assets have since been dropped as a concept. The
							// right segment now selects the plugin-local Blockout Primitives kit,
							// which used to appear as a "dprims" chip among the catalog's own
							// categories.
							.RightLabel(LOCTEXT("BlockoutPrimsSectionTitle", "Blockout Prims"))
							.bRightActive(false)
							.OnSwitched_Lambda([this](bool bRightActive)
							{
								OnClickedAssetScopeButton(!bRightActive);
							})
						]
					]
					.CenterContent()
					[
						SAssignNew(CategoriesPanel, SHorizontalBox)
					]
					.RightContent()
					[
						SNew(SHorizontalBox)
						// Both controls are centred rather than filling: they size to their content now,
						// and a fill slot would stretch them to the header's full height - the search
						// field as a tall box, the flat refresh button as an oversized hover pill around
						// a 14px icon.
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(SBox)
							.WidthOverride_Lambda([this]() -> FOptionalSize
							{
								return GetTickSpaceGeometry().GetLocalSize().X * 0.3f;
							})
							[
								SAssignNew(SearchBox, SSearchBox)
								.Style(&FTheatreAppStyle::Get().GetWidgetStyle<FSearchBoxStyle>("Theatre.SearchBox"))
								.HintText(LOCTEXT("SearchBarHintText", "Search"))
								.OnTextCommitted(this, &STheatreAssetLibrary::OnSearchKeywordCommitted)
							]
						]
						// Blockout tag field, plus its LEADING gap, as ONE slot so a single visibility
						// binding takes the padding with it. Collapsing the field alone would leave
						// its spacer behind as a floating gap in the project scope. The gap that
						// separates this group from the refresh button is the standalone spacer
						// AFTER it, which must stay outside the group so the project scope keeps
						// exactly the search-to-refresh gap it had before.
						//
						// Read once per drag START (see OnDraggingAssetItem) and carried on the drag
						// operation to the drop, so nothing has to be asked for while the drag owns
						// mouse capture.
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(SHorizontalBox)
							// Only meaningful for the blockout kit: it names placed primitives, and
							// nothing on the published-catalog side of the switch reads it.
							.Visibility_Lambda([this]()
							{
								return bIsViewingProjectLibrary ? EVisibility::Collapsed : EVisibility::Visible;
							})
							+ SHorizontalBox::Slot()
							.AutoWidth()
							[
								SNew(SSpacer)
								.Size(10.f)
							]
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							[
								SNew(SBox)
								.WidthOverride(BlockoutTagBoxWidth)
								[
									SAssignNew(BlockoutTagBox, SEditableTextBox)
									.Style(&GetBlockoutTagBoxStyle())
									.HintText(LOCTEXT("BlockoutTagHintText", "Blockout tag"))
									.ToolTipText(LOCTEXT("BlockoutTagToolTip",
										"Names blockout primitives dropped into the viewport: <tag>_1, <tag>_2, ...\nThe name is fixed at placement and is never changed afterwards, so this must be set before dropping a blockout primitive."))
								]
							]
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SSpacer)
							.Size(10.f)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STheatreIconButton)								//Refresh button
							.bFlat(true)
							// Auto-sized around a text-height icon, with the same corner radius, padding
							// and tint as the header's Hide button - the two sit side by side and were
							// reading as different classes of control at a fixed 32 square.
							.Width(0.f)
							.Height(0.f)
							.CornerRadius(RightControlCornerRadius)
							.ContentPadding(RightControlPadding)
							.Icon(FAppStyle::Get().GetBrush("Icons.Refresh"))
							.IconSize(RightControlIconSize)
							.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
							.OnClicked(this, &STheatreAssetLibrary::RefreshAssetList)
						]
					]
					.OnHideClicked(this, &STheatreAssetLibrary::OnHideClicked)
				]
				+SVerticalBox::Slot()
					.VAlign(EVerticalAlignment::VAlign_Fill)
					.HAlign(EHorizontalAlignment::HAlign_Fill)
				[
					// The grid needs its own opaque fill: tile rows no longer paint one (they are
					// transparent so each card's ring is the only selection visual), and this panel is
					// hosted as an overlay/drawer over the viewport, so an unpainted region would show
					// the 3D scene between the cards. Same brush as the header above it.
					SNew(SBorder)
					.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
					.Padding(0.f)
					[
						AssetTileView.ToSharedRef()
					]
				]
		];

	//Build the category menu using the assets list
	BuildCategoryMenu();

	//Open the landing category for the starting scope (project)
	SetViewCategory(DefaultCategoryForScope(true), true);
}

FReply STheatreAssetLibrary::OnHideClicked()
{
	// Collapse the chip-dock drawer this panel is registered as. Re-query the bus every call and
	// never cache it (see ITheatreViewportService): outside Theatre.exe there is no chip dock and
	// this degrades to a no-op.
	//
	// The Id is hardcoded rather than referencing FTheatreEditorModule's descriptor to avoid a
	// TheatreAssetLibrary -> TheatreEditor module dependency (TheatreEditor already depends on
	// TheatreAssetLibrary, so the reverse would be circular). It must stay in sync with
	// MakeAssetLibraryDockDesc in TheatreEditor.cpp.
	if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
	{
		ViewportService->SetDockPanelOpen(FName(TEXT("TheatreAssetLibrary")), false);
	}

	return FReply::Handled();
}

TSharedRef<SAssetTileView> STheatreAssetLibrary::CreateAssetTileView()
{
	return SNew(SAssetTileView)
		.SelectionMode(ESelectionMode::Multi)
		.ListItemsSource(&CurrentAssets)
		// EvenlyDistributed, NOT LeftAligned. LeftAligned dumps the whole per-row remainder against the
		// right edge as one dead block. With the responsive width below the remainder is now sub-unit
		// rather than ~80 units, but spreading even that is still the right default - and it keeps the
		// grid correct if the width ever falls back to the fixed ideal.
		.ItemAlignment(EListItemAlignment::EvenlyDistributed)
		.OnGenerateTile(this, &STheatreAssetLibrary::MakeTileViewWidget)
		.OnContextMenuOpening(this, &STheatreAssetLibrary::CreateContextMenuWidget)
		.OnSelectionChanged(this, &STheatreAssetLibrary::AssetSelectionChanged)
		// Tile size is DERIVED per layout pass from the panel width (see
		// SAssetTileView::GetResponsiveTileWidth) so a row always divides the panel exactly - no dead
		// margin at any display scale. AssetTileIdealWidth is the only number to tune.
		//
		// Both lambdas look the view up through AssetTileView rather than capturing it: the attributes
		// are declared here, DURING the view's own construction, so there is nothing to capture yet.
		// Deferring the lookup to layout time - by which point Construct has assigned AssetTileView -
		// is what breaks that cycle. The IsValid guard covers the window before that assignment.
		.ItemWidth_Lambda([this]()
		{
			return AssetTileView.IsValid() ? AssetTileView->GetResponsiveTileWidth() : AssetTileIdealWidth;
		})
		.ItemHeight_Lambda([this]()
		{
			return AssetTileView.IsValid() ? AssetTileView->GetResponsiveTileHeight() : AssetTileIdealWidth * AssetTileAspect;
		})
		.ScrollbarVisibility(EVisibility::Visible);
}

void STheatreAssetLibrary::BuildCategoryMenu()
{
	Categories.Empty();
	CategoryChips.Empty();
	if (CategoriesPanel)
	{
		CategoriesPanel->ClearChildren();
	}

	// The blockout scope has exactly one category and therefore nothing to choose between, so it
	// gets no chip row at all - a lone "dprims" chip sitting under a switch already labelled
	// "Blockout Prims" would be a second control for a decision that has already been made.
	// DefaultCategoryForScope supplies the category instead; see its comment for why an empty
	// CurrentCategory here would render blank tiles rather than raise anything.
	if (!bIsViewingProjectLibrary)
	{
		return;
	}

	UTheatreAssetLibrarySubsystem* SS = GEditor->GetEditorSubsystem<UTheatreAssetLibrarySubsystem>();

	//Get categories from the Subsystem
	TArray<FString> Cats;
	SS->GetAssetCategories().GetKeys(Cats);

	//Build the Categories list
	for (const FString Cat : Cats)
	{
		// The kit's synthetic category is reachable only through the header switch now, so it must
		// not also appear as a chip beside the catalog's real categories. Filtered HERE rather than
		// by dropping the merge in UTheatreAssetLibrarySubsystem::GetAssetCategories(): that merge
		// is the kit's structural independence from catalog and network state (it is what makes the
		// kit appear with the catalog service down and T: unmounted), and GetAssetsForCategory
		// still needs the same key to resolve the rows.
		if (Cat == FTheatreBlockoutKit::CategoryName())
		{
			continue;
		}

		Categories.Add(FText::FromString(Cat));

		// Appended even when there is no panel to host it, so CategoryChips stays index-aligned with
		// Categories - SetViewCategory pairs them off by index.
		TSharedPtr<STheatreIconToggleButton> Chip = nullptr;

		if (CategoriesPanel)
		{
			CategoriesPanel
			->AddSlot()
			.AutoWidth()
			.Padding(0.f, 0.f, 6.f, 0.f)
			[
				SAssignNew(Chip, STheatreIconToggleButton)
				// Auto-width: a fixed 110 padded every chip out to the width of the longest possible
				// label, which reads as a row of equal slabs rather than as tabs sized to their text.
				.Width(0.f)
				.Height(32.f)
				.ContentPadding(ChipContentPadding)
				.CornerRadius(ChipCornerRadius)
				// Flat when untoggled: only the ACTIVE category carries a fill, so the row reads as
				// one selected tab among plain labels instead of a row of competing buttons.
				.bFlat(true)
				.Label(FText::FromString(Cat))
				.bIsToggled(CurrentCategory.ToString() == Cat)
				.OnToggled_Lambda([this, Cat](bool)
				{
					SetViewCategory(FText::FromString(Cat), bIsViewingProjectLibrary);
				})
			];
		}

		CategoryChips.Add(Chip);
	}
}

FText STheatreAssetLibrary::DefaultCategoryForScope(bool bIsProjectScope) const
{
	if (!bIsProjectScope)
	{
		// One category, no chips, so there is nothing to preserve and nothing to fall back to.
		return FText::FromString(FTheatreBlockoutKit::CategoryName());
	}

	// Keep whatever the user already had selected if the rebuilt list still offers it - a catalog
	// refresh should not silently throw them back to the first category.
	if (Categories.ContainsByPredicate([this](const FText& ThisCat) { return ThisCat.EqualTo(CurrentCategory); }))
	{
		return CurrentCategory;
	}

	return Categories.IsEmpty() ? FText::GetEmpty() : Categories[0];
}

void STheatreAssetLibrary::SetViewCategory(const FText& Category, bool bIsProjectLibrary)
{
	CurrentCategory = Category;
	bIsViewingProjectLibrary = bIsProjectLibrary;

	// Each chip only tracks its own toggle, so the one just clicked turning ON would leave the
	// previous one ON too. Drive the whole row from CurrentCategory instead. Rebuilding the row here
	// is not an option - this runs inside a chip's own click handler, and clearing the panel would
	// destroy that button while its HandleClicked is still on the stack.
	for (int32 Index = 0; Index < CategoryChips.Num() && Index < Categories.Num(); ++Index)
	{
		if (CategoryChips[Index].IsValid())
		{
			CategoryChips[Index]->SetToggled(Categories[Index].EqualTo(CurrentCategory));
		}
	}

	ClearTextureResources();
	CurrentAssetViewSource.Empty();
	CurrentAssets.Empty();

	UTheatreAssetLibrarySettings* Settings = UTheatreAssetLibrarySettings::StaticClass()->GetDefaultObject<UTheatreAssetLibrarySettings>();

	UTheatreAssetLibrarySubsystem* SS = GEditor->GetEditorSubsystem<UTheatreAssetLibrarySubsystem>();
	if (SS)
	{
		FString SearchText = SearchBox->GetText().ToString();
		TArray<FTheatreAsset> CatAssets = SS->GetAssetsForCategory(CurrentCategory.ToString());
		//Show assets in category
		for (FTheatreAsset Asset : CatAssets)
		{
			//If search text exists, enforce keyword filter
			// Name is matched as well as DisplayName: the cards show Name, and a search that cannot
			// find what is written on them would read as broken. DisplayName (the asset code) stays
			// matchable so searching by code still works as it did.
			if (SearchText.IsEmpty() || Asset.Name.Contains(SearchText) || Asset.DisplayName.Contains(SearchText) || Asset.Tags.ContainsByPredicate([SearchText](const FString& InTag)
					{
						return InTag.Compare(SearchText, ESearchCase::IgnoreCase) == 0;
					}))
			{
				TSharedPtr<FTheatreAsset> Ast = MakeShared<FTheatreAsset>();
				Ast->Category = Asset.Category;
				Ast->Name = Asset.Name;
				Ast->DisplayName = Asset.DisplayName;
				Ast->Tags = Asset.Tags;
				Ast->Type = Asset.Type;
				
				// W11 - THUMBNAIL CARRY-THROUGH. A source row that already carries its own texture
				// keeps it, and the GetAssetPath + ImportFileAsTexture2D lookup below is skipped
				// entirely.
				//
				// Load-bearing for the blockout kit: its rows are synthetic and have no path under
				// the T: drive at all, so GetAssetPath would return nothing and every kit tile would
				// render the fallback - five identical grey squares you have to read the label of.
				//
				// In practice this branch is kit-only TODAY: catalog rows arrive from
				// GetAssetsForCategory with AssetPreview null every time (FTheatreAsset::AssetPreview
				// has no UPROPERTY, so FJsonObjectConverter never fills it, and the rows are fresh
				// copies out of ProjectAssetList). So this does NOT currently save the catalog a PNG
				// re-import - it only would if some future provider started handing rows over with
				// their texture already resolved. Stated plainly so nobody credits it with a saving
				// it is not making.
				//
				// OWNERSHIP: no AddToRoot() on this branch, on purpose. A carried texture is owned by
				// whoever produced it - for kit rows that is the subsystem's KitThumbnails UPROPERTY
				// (never rooted), and rooting it here would hand ClearTextureResources() a
				// RemoveFromRoot() that unroots a texture this widget does not own. Catalog rows
				// that fall through to the import below keep the existing rooting discipline
				// unchanged.
				if (Asset.AssetPreview)
				{
					Ast->AssetPreview = Asset.AssetPreview;
				}
				else
				{
					FString USDAssetPath = UTheatreStatics::GetAssetPath(CurrentCategory.ToString(), Asset.Type, Asset.DisplayName);
					FString DirectoryPath, Temp;
					USDAssetPath.Split("/", &DirectoryPath, &Temp, ESearchCase::IgnoreCase, ESearchDir::FromEnd);
					UTexture2D* Texture = FImageUtils::ImportFileAsTexture2D(DirectoryPath / Asset.DisplayName + ".png");
					if (Texture)
					{
						//Adding texture to root so it doesn't get garbage collected
						Texture->AddToRoot();
					}
					else
					{
						Texture = SS->GetFallbackThumbnailTexture();
					}
					Ast->AssetPreview = Texture;
				}

				CurrentAssets.Add(Ast);
			}
		}
	}

	if (AssetTileView)
	{
		//Build items list
		AssetTileView->SetItemsSource(&CurrentAssets);
		AssetTileView->RebuildList();
	}
}

FReply STheatreAssetLibrary::OnCategorySelected(FText Category)
{
	SetViewCategory(Category, bIsViewingProjectLibrary);

	return FReply::Handled();
}

FReply STheatreAssetLibrary::OnClickedAssetScopeButton(bool bIsProjectScope)
{
	//If we are already looking at the requested scope, don't do anything
	if (bIsViewingProjectLibrary == bIsProjectScope) return FReply::Handled();
	
	bIsViewingProjectLibrary = bIsProjectScope;

	// Build the new scope's chip row FIRST - in the project scope DefaultCategoryForScope reads
	// Categories to decide whether the previously selected category still exists, so it has to run
	// against the rebuilt list, not the outgoing one. (In the blockout scope this clears the row and
	// adds nothing.)
	BuildCategoryMenu();

	SetViewCategory(DefaultCategoryForScope(bIsViewingProjectLibrary), bIsViewingProjectLibrary);

	return FReply::Handled();
}

FReply STheatreAssetLibrary::RefreshAssetList()
{
	UTheatreAssetLibrarySubsystem* SS = GEditor->GetEditorSubsystem<UTheatreAssetLibrarySubsystem>();
	if (SS)
	{
		SS->RebuildAssetLibrary();
	}

	return FReply::Handled();
}

void STheatreAssetLibrary::OnAssetListUpdated()
{
	//We have received an updated library from the server. Rebuild the library widgets
	UTheatreAssetLibrarySubsystem* SS = GEditor->GetEditorSubsystem<UTheatreAssetLibrarySubsystem>();

	BuildCategoryMenu();

	//Set view to current category if possible. If not, set to the scope's landing category
	SetViewCategory(DefaultCategoryForScope(bIsViewingProjectLibrary), bIsViewingProjectLibrary);
}

void STheatreAssetLibrary::AssetSelectionChanged(TSharedPtr<FTheatreAsset> Asset, ESelectInfo::Type SelectionType)
{
}

TSharedRef<class ITableRow> STheatreAssetLibrary::MakeTileViewWidget(TSharedPtr<FTheatreAsset> Asset, const TSharedRef<class STableViewBase>& Table)
{
	if (!FText::FromString(Asset->Category).EqualTo(CurrentCategory)) return SNew(STableRow<TSharedPtr<FTheatreAssetDefinition>>, Table);

	// STheatreAssetItem renders its own selection ring, so the row must contribute no fill of its own -
	// see the Theatre.AssetTile.Row token, which also fixes the white framing the engine's default
	// row style painted behind every tile.
	TSharedPtr<STableRow<TSharedPtr<FTheatreAsset>>> TableRowWidget =	SNew(STableRow<TSharedPtr<FTheatreAsset>>, Table)
		.Style(&FTheatreAppStyle::Get().GetWidgetStyle<FTableRowStyle>("Theatre.AssetTile.Row"))
		.OnDragDetected(this, &STheatreAssetLibrary::OnDraggingAssetItem)
		.Padding(5.f);

	// Only fields the catalog actually fills. Bounds and Tags are hardcoded constants in
	// assetlib/fetch_assets.py ({25,25,25} and []), and SourceFile/Asset have no UPROPERTY so
	// FJsonObjectConverter never touches them - listing any of them would be inventing detail.
	// Empty values are skipped rather than shown as a blank row.
	TArray<FTheatreAssetItemDetail> DetailRows;
	auto AddDetailRow = [&DetailRows](const FText& Label, const FString& Value)
	{
		if (!Value.IsEmpty())
		{
			DetailRows.Add({ Label, FText::FromString(Value) });
		}
	};
	AddDetailRow(LOCTEXT("AssetDetailCode", "Code"), Asset->DisplayName);
	AddDetailRow(LOCTEXT("AssetDetailType", "Type"), Asset->Type);
	AddDetailRow(LOCTEXT("AssetDetailCategory", "Category"), Asset->Category);

	TSharedRef<STheatreAssetItem> Item =
		SNew(STheatreAssetItem)
		.IconTexture(Asset->AssetPreview)
		.DetailRows(DetailRows)
		// Name, NOT DisplayName - the two are inverted relative to what they read like. The catalog
		// (assetlib/fetch_assets.py) fills DisplayName with the raw asset code and Name with
		// meta["mvl_client_name"], the human-readable one, so Name is what belongs on a card.
		// DisplayName stays the code everywhere it is load-bearing: the thumbnail path below,
		// GetAssetPath(), and the prim name in AddAssetToStage().
		.Label(FText::FromString(Asset->Name))
		.Subline(FText::FromString(Asset->Type))
		.IsSelected_Lambda([this, Asset]()
		{
			return AssetTileView.IsValid() && AssetTileView->IsItemSelected(Asset);
		});

	TableRowWidget->SetContent(Item);

	return TableRowWidget.ToSharedRef();
}

TSharedPtr<SWidget> STheatreAssetLibrary::CreateContextMenuWidget()
{
	//TODO:: Create a context menu
	return SNullWidget::NullWidget;
}

FString STheatreAssetLibrary::GetCurrentBlockoutTag() const
{
	if (!BlockoutTagBox.IsValid())
	{
		return FString();
	}

	FString BlkOutTag = BlockoutTagBox->GetText().ToString();
	BlkOutTag.TrimStartAndEndInline();
	return BlkOutTag;
}

FReply STheatreAssetLibrary::OnDraggingAssetItem(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	//Create drag operation
	if (MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		TArray<TSharedPtr<FTheatreAsset>> SelectedItems = AssetTileView->GetSelectedItems();

		// THE TAG IS CAPTURED HERE, AT DRAG START - not at the drop. The drop must not raise any UI
		// of its own: a dialog opened while the drag still owns mouse capture is the exact shape of
		// the known Win32/Slate stuck-mouse-capture bug. Reading a panel-side field costs nothing and
		// raises nothing.
		//
		// Resolved for SelectedItems[0] only, matching FAssetLibraryDataDragDropOp::OnDrop, which has
		// always placed only the first item of a multi-select drag (pre-existing, out of scope). A
		// mixed selection whose first item is a catalog asset therefore drags as a catalog asset.
		FTheatreBlockoutPlacement Blockout;
		if (SelectedItems.Num() > 0 && SelectedItems[0].IsValid())
		{
			if (UTheatreAssetLibrarySubsystem* SS = GEditor->GetEditorSubsystem<UTheatreAssetLibrarySubsystem>())
			{
				const TSharedPtr<FTheatreAsset>& Item = SelectedItems[0];

				// DisplayName, not Name: DisplayName carries the kit item's identifier, the same
				// value OnDrop passes to AddAssetToStage as AssetName. Name is the human label.
				if (SS->IsBlockoutKitAsset(Item->Type, Item->Category, Item->DisplayName))
				{
					Blockout.bIsBlockout = true;
					Blockout.Tag = GetCurrentBlockoutTag();
					Blockout.KitSourceDir = SS->GetBlockoutKitItemSourceDir(Item->DisplayName);
					// Blockout.RootPath is left empty: AddAssetToStage resolves it from the Theatre
					// Stage Settings so the setting is read in exactly one place.
				}
			}
		}

		if (TSharedPtr<FDragDropOperation> DragDropOp = AssetLibraryDragDropHelpers::CreateDragOperation(SelectedItems, Blockout))
		{
			return FReply::Handled().BeginDragDrop(DragDropOp.ToSharedRef());
		}
	}

	return FReply::Unhandled();
}

void STheatreAssetLibrary::ClearTextureResources()
{
	//Remove textures from root so it can be garbage collected
	for (TSharedPtr<FTheatreAsset>& Asset : CurrentAssets)
	{
		if (Asset && Asset->AssetPreview && Asset->AssetPreview->GetResource())
		{
			Asset->AssetPreview->RemoveFromRoot();
		}
	}
}

void STheatreAssetLibrary::OnSearchKeywordCommitted(const FText&, ETextCommit::Type)
{
	//Just rebuild the asset view. Search keyword is accounted for there
	OnCategorySelected(CurrentCategory);
}

#undef LOCTEXT_NAMESPACE