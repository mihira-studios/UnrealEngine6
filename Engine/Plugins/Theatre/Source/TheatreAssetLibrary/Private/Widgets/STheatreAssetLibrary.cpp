// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 28/10/2025


#include "Widgets/STheatreAssetLibrary.h"
#include "CoreMinimal.h"
#include "Editor.h"
#include "Widgets/STheatreAssetItem.h"
#include "Widgets/STheatreHeader.h"
#include "FTheatreAppStyle.h"
#include "ITheatreViewportService.h"
#include "Filters/SFilterSearchBox.h"
#include <TheatreAssetLibrarySubsystem.h>
#include <Widgets/Views/STileView.h>
#include "AssetLibraryDragDropHelpers.h"
#include <ImageUtils.h>
#include <TheatreAssetLibrarySettings.h>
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
	constexpr float AssetTileIdealWidth = 100.f;

	/** Tile aspect (height/width), preserved as the derived width flexes so tiles never distort. */
	constexpr float AssetTileAspect = 1.1f;   // the original fixed 110 x 100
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
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.Padding(10.f, 0.f, 0.f, 0.f)
						[
							SNew(SButton)
							.ContentPadding(0.f)
							.OnClicked(this, &STheatreAssetLibrary::OnClickedAssetScopeButton, true)
							.VAlign(EVerticalAlignment::VAlign_Center)
							.Text(LOCTEXT("ProjectAssetsSectionTitle", "Project Assets"))
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SSpacer)
							.Size(10.f)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SButton)
							.ContentPadding(0.f)
							.OnClicked(this, &STheatreAssetLibrary::OnClickedAssetScopeButton, false)
							.Text(LOCTEXT("GlobalAssetsSectionTitle", "Theatre Global Assets"))
						]
					]
					.CenterContent()
					[
						SAssignNew(CategoriesPanel, SHorizontalBox)
					]
					.RightContent()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SBox)
							.WidthOverride_Lambda([this]() -> FOptionalSize
							{
								return GetTickSpaceGeometry().GetLocalSize().X * 0.3f;
							})
							[
								SAssignNew(SearchBox, SFilterSearchBox)
								.HintText(LOCTEXT("SearchBarHintText", "Search"))
								.OnTextCommitted(this, &STheatreAssetLibrary::OnSearchKeywordCommitted)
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
						[
							SNew(SButton)								//Refresh button
							.ContentPadding(0.f)
							.OnClicked(this, &STheatreAssetLibrary::RefreshAssetList)
							[
								SNew(SBox)
								.MaxAspectRatio(1.f)
								.MinAspectRatio(1.f)
								[
									SNew(SImage)
									.Image(FAppStyle::Get().GetBrush("Icons.Refresh"))
									.DesiredSizeOverride(FVector2D(10.f))
								]
							]
						]
					]
					.OnHideClicked(this, &STheatreAssetLibrary::OnHideClicked)
				]
				+SVerticalBox::Slot()
					.VAlign(EVerticalAlignment::VAlign_Fill)
					.HAlign(EHorizontalAlignment::HAlign_Fill)
				[
					AssetTileView.ToSharedRef()
				]
		];

	//Build the category menu using the assets list
	BuildCategoryMenu();

	//Open the first category for viewing
	SetViewCategory(Categories.IsEmpty() ? FText::GetEmpty() : Categories[0], true);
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
	if (CategoriesPanel)
	{
		CategoriesPanel->ClearChildren();
	}

	UTheatreAssetLibrarySubsystem* SS = GEditor->GetEditorSubsystem<UTheatreAssetLibrarySubsystem>();

	//Get categories from the Subsystem
	TArray<FString> Cats;
	SS->GetAssetCategories().GetKeys(Cats);

	//Build the Categories list
	for (const FString Cat : Cats)
	{
		Categories.Add(FText::FromString(Cat));
		if (CategoriesPanel)
		{
			CategoriesPanel
			->AddSlot()
			.AutoWidth()
			[
				SNew(SCheckBox)
				.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
				.IsChecked_Lambda([this, Cat]()
				{
					return CurrentCategory.ToString() == Cat ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this, Cat](ECheckBoxState)
				{
					SetViewCategory(FText::FromString(Cat), bIsViewingProjectLibrary);
				})
				[
					SNew(STextBlock)
					.Text(FText::FromString(Cat))
					.Margin(FMargin(4.f, 2.f))
				]
			];
		}
	}
}

void STheatreAssetLibrary::SetViewCategory(const FText& Category, bool bIsProjectLibrary)
{
	CurrentCategory = Category;
	bIsViewingProjectLibrary = bIsProjectLibrary;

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
			if (SearchText.IsEmpty() || Asset.DisplayName.Contains(SearchText) || Asset.Tags.ContainsByPredicate([SearchText](const FString& InTag)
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

	//Build current scope assets category list
	BuildCategoryMenu();
	
	//If we were currently looking at a category available in the new list, set that category as the viewing category. Else open first category
	SetViewCategory(Categories.IsEmpty() ? FText::GetEmpty() : Categories.ContainsByPredicate([this](const FText& ThisCat)
		{
			return ThisCat.EqualTo(CurrentCategory);
		}
	) ? CurrentCategory : Categories[0], bIsViewingProjectLibrary);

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

	//Set view to current category if possible. If not, set to first category
	SetViewCategory(Categories.IsEmpty() ? FText::GetEmpty() : Categories.ContainsByPredicate([this](const FText& ThisCat)
			{
				return ThisCat.EqualTo(CurrentCategory);
			}
			)? CurrentCategory : Categories[0], bIsViewingProjectLibrary);
}

void STheatreAssetLibrary::AssetSelectionChanged(TSharedPtr<FTheatreAsset> Asset, ESelectInfo::Type SelectionType)
{
}

TSharedRef<class ITableRow> STheatreAssetLibrary::MakeTileViewWidget(TSharedPtr<FTheatreAsset> Asset, const TSharedRef<class STableViewBase>& Table)
{
	if (!FText::FromString(Asset->Category).EqualTo(CurrentCategory)) return SNew(STableRow<TSharedPtr<FTheatreAssetDefinition>>, Table);

	TSharedPtr<STableRow<TSharedPtr<FTheatreAsset>>> TableRowWidget =	SNew(STableRow<TSharedPtr<FTheatreAsset>>, Table)
		.OnDragDetected(this, &STheatreAssetLibrary::OnDraggingAssetItem)
		.Padding(5.f);

	TSharedRef<STheatreAssetItem> Item =
		SNew(STheatreAssetItem)
		.AssetInfo(Asset);

	TableRowWidget->SetContent(Item);

	return TableRowWidget.ToSharedRef();
}

TSharedPtr<SWidget> STheatreAssetLibrary::CreateContextMenuWidget()
{
	//TODO:: Create a context menu
	return SNullWidget::NullWidget;
}

FReply STheatreAssetLibrary::OnDraggingAssetItem(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	//Create drag operation
	if (MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		TArray<TSharedPtr<FTheatreAsset>> SelectedItems = AssetTileView->GetSelectedItems();

		if (TSharedPtr<FDragDropOperation> DragDropOp = AssetLibraryDragDropHelpers::CreateDragOperation(SelectedItems))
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