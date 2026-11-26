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
#include "TheatreAssetLibraryLog.h"
#include "TheatreThumbnailCache.h"
#include "HAL/PlatformTime.h"
#include "UObject/StrongObjectPtr.h"
#include <TheatreAssetLibrarySettings.h>
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/SOverlay.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SPanel.h"
#include "Layout/ArrangedChildren.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Brushes/SlateNoResource.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Text/STextBlock.h"
#include "ToolMenus.h"
#include "Engine/Texture2D.h"
#include "TheatreStatics.h"
#include "TheatreAssetGenerate.h"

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
	constexpr float ChipGap = 6.f;
	constexpr float ChipHeight = 32.f;

	/** The category row's height. TheatreEditor's TheatreAssetLibraryStripHeight grew by exactly this. */
	constexpr float CategoryRowHeight = 44.f;

	/** A tile whose asset is not on disk: dimmed under a badge saying why. Same corner radius as the card. */
	const FSlateBrush* GetUnavailableDimBrush()
	{
		static const FSlateRoundedBoxBrush Brush(FLinearColor(0.f, 0.f, 0.f, 0.55f), 8.f);
		return &Brush;
	}

	const FSlateBrush* GetBadgeBrush(bool bAccent)
	{
		static const FSlateRoundedBoxBrush Plain(FLinearColor(0.06f, 0.06f, 0.09f, 0.92f), 6.f);
		static const FSlateRoundedBoxBrush Accent(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"), 6.f);
		return bAccent ? &Accent : &Plain;
	}

	void Notify(const FText& Text, SNotificationItem::ECompletionState State = SNotificationItem::CS_None)
	{
		FNotificationInfo Info(Text);
		Info.ExpireDuration = 4.f;
		Info.bUseLargeFont = false;
		if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Item->SetCompletionState(State);
		}
	}

	/** "+ N" menu rows: flat until hovered. */
	constexpr float MenuRowCornerRadius = 6.f;
	const FButtonStyle& GetMenuRowStyle()
	{
		static const FButtonStyle Style = []()
		{
			const FSlateRoundedBoxBrush Hover(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ButtonDefault"), MenuRowCornerRadius);
			return FButtonStyle()
				.SetNormal(FSlateNoResource())
				.SetHovered(Hover)
				.SetPressed(Hover)
				.SetDisabled(FSlateNoResource())
				.SetNormalPadding(FMargin(10.f, 6.f))
				.SetPressedPadding(FMargin(10.f, 6.f));
		}();
		return Style;
	}
}

/**
 * One row of category chips that never overflows: lays out as many chips as fit the row's width, in order, plus
 * the PINNED chip (the selected category) wherever it falls, and the last child (the "+ N" button) after them when
 * anything is left out, the whole group centred in the row. A chip left out is simply not arranged - not painted, not clickable - so nothing has to be
 * rebuilt as the panel is resized. The row's own desired width is 0, so it can never push the panel wider.
 */
class SCategoryOverflowRow : public SPanel
{
public:
	SLATE_BEGIN_ARGS(SCategoryOverflowRow) : _Gap(6.f) {}
		/** Index of the chip that must stay visible (the selected category); INDEX_NONE for none. */
		SLATE_ATTRIBUTE(int32, PinnedIndex)
		SLATE_ARGUMENT(float, Gap)
	SLATE_END_ARGS()

	SCategoryOverflowRow() : Children(this) {}

	void Construct(const FArguments& InArgs)
	{
		PinnedIndex = InArgs._PinnedIndex;
		Gap = InArgs._Gap;
	}

	/** Replaces every chip; More is the "+ N" button, kept last. */
	void SetChips(const TArray<TSharedRef<SWidget>>& Chips, const TSharedRef<SWidget>& More)
	{
		Children.Empty();
		for (const TSharedRef<SWidget>& Chip : Chips)
		{
			Children.Add(Chip);
		}
		Children.Add(More);
		NumChips = Chips.Num();
		Shown.Init(true, NumChips);
		Invalidate(EInvalidateWidgetReason::Layout);
	}

	/** Whether chip i was left out at the last layout pass (what the "+ N" menu lists). */
	bool IsHidden(int32 Index) const { return Shown.IsValidIndex(Index) && !Shown[Index]; }

	int32 GetHiddenCount() const
	{
		int32 Count = 0;
		for (const bool bShown : Shown)
		{
			Count += bShown ? 0 : 1;
		}
		return Count;
	}

	virtual FChildren* GetChildren() override { return &Children; }

	virtual FVector2D ComputeDesiredSize(float) const override
	{
		float Height = 0.f;
		for (int32 Index = 0; Index < Children.Num(); ++Index)
		{
			Height = FMath::Max(Height, Children[Index]->GetDesiredSize().Y);
		}
		return FVector2D(0.f, Height);
	}

	virtual void OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const override
	{
		if (Children.Num() == 0)
		{
			return;
		}
		const FVector2D Size = AllottedGeometry.GetLocalSize();
		TArray<float> Widths;
		float Total = 0.f;
		for (int32 Index = 0; Index < NumChips; ++Index)
		{
			Widths.Add(Children[Index]->GetDesiredSize().X);
			Total += Widths.Last() + (Index > 0 ? Gap : 0.f);
		}

		Shown.Init(false, NumChips);
		if (Total <= Size.X)
		{
			Shown.Init(true, NumChips);
		}
		else
		{
			// Room left once the "+ N" button and its gap are taken. The pinned chip is placed first so it can
			// never be the one squeezed out; the others fill in order and stop at the first that does not fit
			// (a later, shorter chip is not slotted in: the row keeps the list's order readable).
			const float Budget = Size.X - Children[NumChips]->GetDesiredSize().X - Gap;
			const int32 Pin = PinnedIndex.Get(INDEX_NONE);
			float Used = 0.f;
			if (Widths.IsValidIndex(Pin))
			{
				Shown[Pin] = true;
				Used = Widths[Pin];
			}
			for (int32 Index = 0; Index < NumChips; ++Index)
			{
				if (Index == Pin)
				{
					continue;
				}
				const float Next = Used + (Used > 0.f ? Gap : 0.f) + Widths[Index];
				if (Next > Budget)
				{
					break;
				}
				Shown[Index] = true;
				Used = Next;
			}
		}

		// Centred: the placed group's width (chips, gaps, "+ N" when shown), and half the slack before it.
		const bool bShowMore = GetHiddenCount() > 0;
		float Content = 0.f;
		int32 Placed = 0;
		for (int32 Index = 0; Index < NumChips; ++Index)
		{
			if (Shown[Index])
			{
				Content += Widths[Index];
				++Placed;
			}
		}
		if (bShowMore)
		{
			Content += Children[NumChips]->GetDesiredSize().X;
			++Placed;
		}
		Content += Gap * FMath::Max(0, Placed - 1);

		float X = FMath::Max(0.f, (Size.X - Content) * 0.5f);
		auto Place = [&](int32 ChildIndex, float Width)
		{
			const TSharedRef<SWidget>& Child = Children[ChildIndex];
			if (!ArrangedChildren.Accepts(Child->GetVisibility()))
			{
				return;
			}
			const float Height = FMath::Min(Child->GetDesiredSize().Y, Size.Y);
			ArrangedChildren.AddWidget(AllottedGeometry.MakeChild(Child, FVector2D(Width, Height),
				FSlateLayoutTransform(FVector2D(X, (Size.Y - Height) * 0.5f))));
			X += Width + Gap;
		};
		for (int32 Index = 0; Index < NumChips; ++Index)
		{
			if (Shown[Index])
			{
				Place(Index, Widths[Index]);
			}
		}
		if (bShowMore)
		{
			Place(NumChips, Children[NumChips]->GetDesiredSize().X);
		}
	}

private:
	TSlotlessChildren<SWidget> Children;
	TAttribute<int32> PinnedIndex;
	float Gap = 6.f;
	int32 NumChips = 0;
	/** Written by OnArrangeChildren (a const layout pass), read by the "+ N" button and its menu. */
	mutable TArray<bool> Shown;
};

namespace
{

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

/**
 * A catalog tile whose thumbnail STREAMS in: it shows the fallback at once, asks the thumbnail cache for its PNG
 * when it is generated (i.e. visible), and swaps the image in when the load lands.
 *
 * It PINS the texture it shows (TStrongObjectPtr) for its own lifetime. That is what makes the cache's LRU
 * eviction safe: the card's brush holds only a raw resource pointer, which GC cannot see, so without this pin an
 * evicted texture could be collected while still on screen.
 */
class SStreamingThumbnailTile : public SCompoundWidget
{
public:
	// Alias, not spelled out inline: the comma in the template arguments would split the SLATE_ARGUMENT macro.
	using FThumbnailCachePtr = TSharedPtr<FTheatreThumbnailCache, ESPMode::ThreadSafe>;

	SLATE_BEGIN_ARGS(SStreamingThumbnailTile) {}
		SLATE_ARGUMENT(TSharedPtr<STheatreAssetItem>, Item)
		SLATE_ARGUMENT(FString, ThumbnailPath)
		SLATE_ARGUMENT(FThumbnailCachePtr, Cache)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args)
	{
		Item = Args._Item;
		ThumbnailPath = Args._ThumbnailPath;
		Cache = Args._Cache;

		ChildSlot
		[
			Item.ToSharedRef()
		];

		const TSharedPtr<FTheatreThumbnailCache, ESPMode::ThreadSafe> PinnedCache = Cache.Pin();
		if (!PinnedCache.IsValid() || ThumbnailPath.IsEmpty())
		{
			return;
		}

		if (UTexture2D* Ready = PinnedCache->Request(ThumbnailPath))
		{
			Show(Ready);
			return;
		}

		if (PinnedCache->GetState(ThumbnailPath) == FTheatreThumbnailCache::EState::Missing)
		{
			return;	// known missing: keep the fallback, do not wait for anything
		}

		LoadedHandle = PinnedCache->OnThumbnailLoaded().AddSP(this, &SStreamingThumbnailTile::HandleLoaded);
	}

	virtual ~SStreamingThumbnailTile() override
	{
		Unsubscribe();
	}

private:
	void HandleLoaded(const FString& Path, UTexture2D* Texture)
	{
		if (Path != ThumbnailPath)
		{
			return;
		}
		Unsubscribe();	// removal during a broadcast is safe for multicast delegates
		if (Texture)
		{
			Show(Texture);
		}
	}

	void Show(UTexture2D* Texture)
	{
		ShownTexture.Reset(Texture);
		Item->SetIconTexture(Texture);
	}

	void Unsubscribe()
	{
		if (LoadedHandle.IsValid())
		{
			if (const TSharedPtr<FTheatreThumbnailCache, ESPMode::ThreadSafe> PinnedCache = Cache.Pin())
			{
				PinnedCache->OnThumbnailLoaded().Remove(LoadedHandle);
			}
			LoadedHandle.Reset();
		}
	}

	TSharedPtr<STheatreAssetItem> Item;
	FString ThumbnailPath;
	TWeakPtr<FTheatreThumbnailCache, ESPMode::ThreadSafe> Cache;
	FDelegateHandle LoadedHandle;
	TStrongObjectPtr<UTexture2D> ShownTexture;
};

STheatreAssetLibrary::~STheatreAssetLibrary()
{
	CurrentAssetViewSource.Empty();
	CurrentAssets.Empty();
}

int32 STheatreAssetLibrary::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	if (!bLoggedFirstPaint)
	{
		bLoggedFirstPaint = true;
		UE_LOG(LogTheatreAssetLibrary, Log, TEXT("Asset library first paint: %.1f ms after the panel was constructed, %d tiles in the current view."),
			(FPlatformTime::Seconds() - ConstructStartSeconds) * 1000.0, CurrentAssets.Num());
	}
	return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
}

void STheatreAssetLibrary::Construct(const FArguments& Args)
{
	ConstructStartSeconds = FPlatformTime::Seconds();

	UTheatreAssetLibrarySubsystem* SS = GEditor->GetEditorSubsystem<UTheatreAssetLibrarySubsystem>();

	if (SS)
	{
		// BindSP, not BindRaw: the listing now lands from a background fetch, possibly after this panel is gone.
		// A raw binding was never unbound in the destructor, so that late broadcast would call into freed memory.
		SS->GetOnAssetsListUpdated().BindSP(this, &STheatreAssetLibrary::OnAssetListUpdated);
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
					.Subtitle_Lambda([this]()
				{
					// "refreshing" while the background listing fetch runs: the shelf is already usable (cached
					// list), this just says a newer one may replace it.
					const UTheatreAssetLibrarySubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UTheatreAssetLibrarySubsystem>() : nullptr;
					const bool bRefreshing = Subsystem && Subsystem->IsCatalogRefreshInFlight();
					const int32 Count = CurrentAssets.Num();
					return FText::FromString(FString::Printf(TEXT("%d %s%s"), Count, Count == 1 ? TEXT("asset") : TEXT("assets"),
						bRefreshing ? TEXT(" - refreshing...") : TEXT("")));
				})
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
					// No CenterContent: the categories used to be a chip row here, with no width limit, so they
					// ran under the search box, refresh and Hide. They have their own row now (BuildCategoryRow).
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
				.AutoHeight()
				[
					BuildCategoryRow()
				]
				// Non-blocking refresh notice: a failed background fetch keeps the cached list on screen and says
				// so here. Collapsed (no height) whenever the last refresh succeeded. Project scope only - the
				// blockout kit never depends on the catalog.
				+SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBorder)
					.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
					.Padding(FMargin(12.f, 4.f))
					.Visibility_Lambda([this]()
					{
						const UTheatreAssetLibrarySubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UTheatreAssetLibrarySubsystem>() : nullptr;
						return (bIsViewingProjectLibrary && Subsystem && !Subsystem->GetLastCatalogRefreshError().IsEmpty())
							? EVisibility::Visible : EVisibility::Collapsed;
					})
					[
						SNew(STextBlock)
						.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
						.Text_Lambda([]()
						{
							const UTheatreAssetLibrarySubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UTheatreAssetLibrarySubsystem>() : nullptr;
							if (!Subsystem)
							{
								return FText::GetEmpty();
							}
							const FText Error = FText::FromString(Subsystem->GetLastCatalogRefreshError());
							return Subsystem->HasCatalogListing()
								? FText::Format(LOCTEXT("CatalogRefreshFailedCached", "Couldn't refresh: {0}; showing cached list"), Error)
								: FText::Format(LOCTEXT("CatalogRefreshFailedEmpty", "Couldn't load the asset catalog: {0}"), Error);
						})
					]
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

	UE_LOG(LogTheatreAssetLibrary, Log, TEXT("Asset library panel constructed in %.1f ms (%d tiles in the landing category)."),
		(FPlatformTime::Seconds() - ConstructStartSeconds) * 1000.0, CurrentAssets.Num());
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

TSharedRef<SWidget> STheatreAssetLibrary::BuildCategoryRow()
{
	return SNew(SBorder)
		// Opaque for the same reason as the grid: the panel is an overlay over the viewport.
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
		.Padding(FMargin(16.f, 0.f))
		// The blockout scope has one category and nothing to choose: no row, as there was no chip row.
		.Visibility_Lambda([this]() { return bIsViewingProjectLibrary ? EVisibility::Visible : EVisibility::Collapsed; })
		[
			SNew(SBox)
			.HeightOverride(CategoryRowHeight)
			.VAlign(VAlign_Center)
			[
				SAssignNew(CategoryRow, SCategoryOverflowRow)
				.Gap(ChipGap)
				.PinnedIndex_Lambda([this]()
				{
					return Categories.IndexOfByPredicate([this](const FText& Cat) { return Cat.EqualTo(CurrentCategory); });
				})
			]
		];
}

TSharedRef<SWidget> STheatreAssetLibrary::BuildOverflowMenu()
{
	OverflowFilter.Reset();

	TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
	for (int32 Index = 0; Index < Categories.Num(); ++Index)
	{
		if (!CategoryRow.IsValid() || !CategoryRow->IsHidden(Index))
		{
			continue;
		}
		const FText Cat = Categories[Index];
		Rows->AddSlot()
		.AutoHeight()
		[
			SNew(SButton)
			.ButtonStyle(&GetMenuRowStyle())
			.Visibility_Lambda([this, Cat]()
			{
				return (OverflowFilter.IsEmpty() || Cat.ToString().Contains(OverflowFilter, ESearchCase::IgnoreCase))
					? EVisibility::Visible : EVisibility::Collapsed;
			})
			.OnClicked_Lambda([this, Cat]()
			{
				// The picked category becomes the pinned chip, so it moves onto the row (pushing the last chip
				// that no longer fits into this menu).
				SetViewCategory(Cat, bIsViewingProjectLibrary);
				if (CategoryMoreButton.IsValid())
				{
					CategoryMoreButton->SetIsOpen(false);
				}
				return FReply::Handled();
			})
			[
				SNew(STextBlock)
				.Text(Cat)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
			]
		];
	}

	TSharedPtr<SSearchBox> Filter;
	TSharedRef<SWidget> Menu = SNew(SBorder)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
		.Padding(6.f)
		[
			SNew(SBox)
			.WidthOverride(240.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, 6.f)
				[
					SAssignNew(Filter, SSearchBox)
					.Style(&FTheatreAppStyle::Get().GetWidgetStyle<FSearchBoxStyle>("Theatre.SearchBox"))
					.HintText(LOCTEXT("CategoryFilterHintText", "Filter categories"))
					.OnTextChanged_Lambda([this](const FText& Text) { OverflowFilter = Text.ToString().TrimStartAndEnd(); })
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBox)
					.MaxDesiredHeight(280.f)
					[
						SNew(SScrollBox)
						+ SScrollBox::Slot()
						[
							Rows
						]
					]
				]
			]
		];

	if (CategoryMoreButton.IsValid())
	{
		CategoryMoreButton->SetMenuContentWidgetToFocus(Filter);
	}
	return Menu;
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
	TArray<TSharedRef<SWidget>> RowChips;

	// The blockout scope has exactly one category and therefore nothing to choose between, so it
	// gets no category row at all - a lone "dprims" chip under a switch already labelled
	// "Blockout Prims" would be a second control for a decision that has already been made.
	// DefaultCategoryForScope supplies the category instead; see its comment for why an empty
	// CurrentCategory here would render blank tiles rather than raise anything.
	if (!bIsViewingProjectLibrary)
	{
		if (CategoryRow.IsValid())
		{
			CategoryRow->SetChips({}, SNullWidget::NullWidget);
		}
		return;
	}

	UTheatreAssetLibrarySubsystem* SS = GEditor->GetEditorSubsystem<UTheatreAssetLibrarySubsystem>();

	//Get categories from the Subsystem
	TArray<FString> Cats;
	SS->GetAssetCategories().GetKeys(Cats);
	// Alphabetical, any case: the row and the "+ N" menu are scanned by eye, and map order meant nothing to the
	// artist. This also decides the landing category (the first) when nothing is selected yet.
	Cats.Sort([](const FString& A, const FString& B) { return A.Compare(B, ESearchCase::IgnoreCase) < 0; });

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

		// Appended even when there is no row to host it, so CategoryChips stays index-aligned with
		// Categories - SetViewCategory pairs them off by index.
		TSharedPtr<STheatreIconToggleButton> Chip = nullptr;

		if (CategoryRow.IsValid())
		{
			RowChips.Add(
				SAssignNew(Chip, STheatreIconToggleButton)
				// Auto-width: a fixed 110 padded every chip out to the width of the longest possible
				// label, which reads as a row of equal slabs rather than as tabs sized to their text.
				.Width(0.f)
				.Height(ChipHeight)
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
				}));
		}

		CategoryChips.Add(Chip);
	}

	if (CategoryRow.IsValid())
	{
		CategoryRow->SetChips(RowChips,
			SAssignNew(CategoryMoreButton, SComboButton)
			.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
			.HasDownArrow(true)
			.ToolTipText(LOCTEXT("MoreCategoriesToolTip", "Categories that do not fit the row"))
			.OnGetMenuContent(this, &STheatreAssetLibrary::BuildOverflowMenu)
			.ButtonContent()
			[
				// Min width so "+ 9" -> "+ 10" does not change the button's width (and so the row's fit).
				SNew(SBox)
				.MinDesiredWidth(44.f)
				.HAlign(HAlign_Center)
				[
					SNew(STextBlock)
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
					.Text_Lambda([this]()
					{
						return FText::Format(LOCTEXT("MoreCategoriesLabel", "+ {0}"),
							FText::AsNumber(CategoryRow.IsValid() ? CategoryRow->GetHiddenCount() : 0));
					})
				]
			]);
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
	// is not an option - this runs inside a chip's own click handler, and clearing the row would
	// destroy that button while its HandleClicked is still on the stack. (The row re-pins the new
	// selection itself on its next layout pass: PinnedIndex reads CurrentCategory.)
	for (int32 Index = 0; Index < CategoryChips.Num() && Index < Categories.Num(); ++Index)
	{
		if (CategoryChips[Index].IsValid())
		{
			CategoryChips[Index]->SetToggled(Categories[Index].EqualTo(CurrentCategory));
		}
	}

	CurrentAssetViewSource.Empty();
	CurrentAssets.Empty();

	// IN-MEMORY ONLY from here on: no Python, no disk. Thumbnails are requested by the tiles as they are
	// generated (MakeTileViewWidget), not here.
	UTheatreAssetLibrarySubsystem* SS = GEditor->GetEditorSubsystem<UTheatreAssetLibrarySubsystem>();
	if (SS)
	{
		// The outgoing view's not-yet-started thumbnail loads would otherwise run ahead of the new view's.
		if (const TSharedPtr<FTheatreThumbnailCache, ESPMode::ThreadSafe> ThumbnailCache = SS->GetThumbnailCache())
		{
			ThumbnailCache->CancelQueued();
		}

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
				Ast->ThumbnailPath = Asset.ThumbnailPath;
				// Field-by-field copy: a new FTheatreAsset field the tiles read MUST be added here too. Missing
				// this line made every "missing" asset look published (no badge, draggable, a T: thumbnail lookup).
				Ast->Availability = Asset.Availability;

				// W11 - THUMBNAIL CARRY-THROUGH. A source row that already carries its own texture
				// keeps it, and the thumbnail streaming is skipped entirely.
				//
				// Load-bearing for the blockout kit: its rows are synthetic and have no path under
				// the T: drive at all, so there is no PNG to stream and every kit tile would render
				// the fallback - five identical grey squares you have to read the label of.
				//
				// This branch is kit-only: catalog rows arrive from GetAssetsForCategory with
				// AssetPreview null every time (FTheatreAsset::AssetPreview has no UPROPERTY, so
				// FJsonObjectConverter never fills it, and the rows are fresh copies out of
				// ProjectAssetList).
				//
				// OWNERSHIP: a carried texture is owned by whoever produced it - for kit rows that is
				// the subsystem's KitThumbnails UPROPERTY (never rooted). Catalog rows start on the
				// subsystem-owned fallback; their real thumbnail streams into the TILE
				// (SStreamingThumbnailTile), which pins it - nothing is AddToRoot()'d any more.
				Ast->AssetPreview = Asset.AssetPreview ? Asset.AssetPreview : SS->GetFallbackThumbnailTexture();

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

	// RebuildAssetLibrary only broadcasts when the listing CHANGED, but it always forgets the loaded thumbnails
	// (that is how a re-rendered PNG is picked up). Regenerate the visible tiles so they re-request them.
	SetViewCategory(DefaultCategoryForScope(bIsViewingProjectLibrary), bIsViewingProjectLibrary);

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
	// A left click on an asset that is not on disk offers what CAN be done with it (there is nothing to drag).
	// Right-click reaches the same menu through CreateContextMenuWidget.
	if (SelectionType == ESelectInfo::OnMouseClick && Asset.IsValid() && (Asset->IsMissingOnDisk() || Asset->IsLocalOnly()))
	{
		FSlateApplication::Get().PushMenu(SharedThis(this), FWidgetPath(), MakeAssetActionMenu(Asset),
			FSlateApplication::Get().GetCursorPos(), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
	}
}

bool STheatreAssetLibrary::IsGenerating(const FTheatreAsset& Asset) const
{
	// The Generate It window (TheatreEditor) owns the answer: true only while a window for this asset is building a version.
	const FTheatreGenerateWindowHooks& Hooks = FTheatreGenerateWindowHooks::Get();
	return Hooks.IsBuilding && Hooks.IsBuilding(TheatreAssetGenerate::MakeKey(Asset));
}

TSharedRef<SWidget> STheatreAssetLibrary::MakeAssetActionMenu(TSharedPtr<FTheatreAsset> Asset)
{
	FMenuBuilder Menu(/*bInShouldCloseWindowAfterMenuSelection*/ true, nullptr);
	if (Asset->IsLocalOnly())
	{
		Menu.BeginSection("AssetLocalOnly", LOCTEXT("AssetLocalOnlySection", "Only on this machine"));
		Menu.AddMenuEntry(
			LOCTEXT("AssetLocalOnlyEntry", "Publish it to place it"),
			LOCTEXT("AssetLocalOnlyToolTip", "This asset is in your local project folder but not on the server. Placing it would put a path only this machine has into the shared scene, so it can be placed once it is published."),
			FSlateIcon(),
			FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })));
		Menu.EndSection();
		return Menu.MakeWidget();
	}

	Menu.BeginSection("AssetGenerate", LOCTEXT("AssetGenerateSection", "AI Genesis"));

	// Doc 135 s1: theatre_py decides who may be generated (generate_session_open's `allowed` / `refusal`); C++ keeps no
	// list. A window already building this asset is always reachable, whatever the gate says.
	const bool bBuilding = IsGenerating(*Asset);
	const bool bWindowAvailable = static_cast<bool>(FTheatreGenerateWindowHooks::Get().OpenWindow);
	FTheatreGenerateGate Gate;
	if (bBuilding)
	{
		Gate.bAllowed = true;
	}
	else if (!bWindowAvailable)
	{
		Gate.Reason = TEXT("The Generate It window is not available: the TheatreEditor module is not loaded.");
	}
	else
	{
		Gate = TheatreAssetGenerate::QueryGate(*Asset);
	}

	const FText ToolTip = Gate.bAllowed
		? FText::Format(LOCTEXT("AssetGenerateToolTip", "{0} is in the catalog but has not been made yet. Open Generate It to build it with the set-design agent."), FText::FromString(Asset->Name))
		: FText::FromString(Gate.Reason);
	Menu.AddMenuEntry(
		bBuilding ? LOCTEXT("AssetGeneratingEntry", "Generating... (show the window)") : LOCTEXT("AssetGenerateEntry", "Generate It"),
		ToolTip,
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Plus"),
		FUIAction(
			FExecuteAction::CreateSP(this, &STheatreAssetLibrary::RequestGenerate, Asset),
			FCanExecuteAction::CreateLambda([bAllowed = Gate.bAllowed]() { return bAllowed; })));
	if (!Gate.bAllowed && !Gate.Reason.IsEmpty())
	{
		// The canvas's Refused board: the reason sits under the disabled entry, not only in its tooltip.
		Menu.AddWidget(
			SNew(SBox)
			.MaxDesiredWidth(300.f)
			.Padding(FMargin(10.f, 2.f, 10.f, 8.f))
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
				.Text(FText::FromString(Gate.Reason))
			],
			FText::GetEmpty(), /*bNoIndent*/ true);
	}
	Menu.EndSection();
	return Menu.MakeWidget();
}

void STheatreAssetLibrary::RequestGenerate(TSharedPtr<FTheatreAsset> Asset)
{
	if (!Asset.IsValid())
	{
		return;
	}
	// The window (TheatreEditor) opens, or comes forward if this asset already has one.
	if (const TFunction<void(const FTheatreAsset&)>& Open = FTheatreGenerateWindowHooks::Get().OpenWindow)
	{
		Open(*Asset);
	}
	else
	{
		Notify(LOCTEXT("AssetGenerateUnavailable", "The Generate It window is not available: the TheatreEditor module is not loaded."),
			SNotificationItem::CS_Fail);
	}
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

	// Catalog rows stream their thumbnail in now that the tile exists (= is about to be visible). Kit rows
	// already carry their own texture (W11) and are shown as they are.
	UTheatreAssetLibrarySubsystem* SS = GEditor->GetEditorSubsystem<UTheatreAssetLibrarySubsystem>();
	const bool bStreamThumbnail = SS && !SS->IsBlockoutKitAsset(Asset->Type, Asset->Category, Asset->DisplayName);

	// A streaming tile starts on the subsystem-owned fallback, NEVER on Asset->AssetPreview: for a catalog row
	// that field may hold a streamed texture a drag start put there (OnDraggingAssetItem), which nothing pins
	// once that tile is gone - the cache may have evicted it and GC collected it since.
	UTexture2D* InitialIcon = bStreamThumbnail ? SS->GetFallbackThumbnailTexture() : Asset->AssetPreview;

	TSharedRef<STheatreAssetItem> Item =
		SNew(STheatreAssetItem)
		.IconTexture(InitialIcon)
		.DetailRows(DetailRows)
		// Name, NOT DisplayName - the two are inverted relative to what they read like. The catalog
		// (assetlib/fetch_assets.py) fills DisplayName with the raw asset code and Name with
		// meta["mvl_client_name"], the human-readable one, so Name is what belongs on a card.
		// DisplayName stays the code everywhere it is load-bearing: the thumbnail path,
		// GetAssetPath(), and the prim name in AddAssetToStage().
		.Label(FText::FromString(Asset->Name))
		.Subline(FText::FromString(Asset->Type))
		.IsSelected_Lambda([this, Asset]()
		{
			return AssetTileView.IsValid() && AssetTileView->IsItemSelected(Asset);
		});

	// A missing asset has no folder, so no thumbnail to stream: it stays on the fallback under the dim layer.
	TSharedRef<SWidget> Card = Item;
	if (bStreamThumbnail && !Asset->IsMissingOnDisk())
	{
		Card = SNew(SStreamingThumbnailTile)
			.Item(Item)
			.ThumbnailPath(SS->ResolveThumbnailPath(*Asset))
			.Cache(SS->GetThumbnailCache());
	}

	if (!Asset->IsMissingOnDisk() && !Asset->IsLocalOnly())
	{
		TableRowWidget->SetContent(Card);
		return TableRowWidget.ToSharedRef();
	}

	// Not placeable from here: dimmed, with a badge saying why. Both layers ignore the mouse, so the card under
	// them still selects, hovers and shows its tooltip as before.
	const bool bMissing = Asset->IsMissingOnDisk();
	TableRowWidget->SetContent(
		SNew(SOverlay)
		+ SOverlay::Slot()
		[
			Card
		]
		+ SOverlay::Slot()
		[
			SNew(SBorder)
			.Visibility(EVisibility::HitTestInvisible)
			.BorderImage(GetUnavailableDimBrush())
			// Generating keeps the dim: nothing is placeable until the asset really lands on disk.
		]
		+ SOverlay::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.Padding(6.f)
		[
			SNew(SBorder)
			.Visibility(EVisibility::HitTestInvisible)
			.Padding(FMargin(6.f, 2.f))
			.BorderImage_Lambda([this, Asset]() { return GetBadgeBrush(IsGenerating(*Asset)); })
			[
				SNew(STextBlock)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
				.Text_Lambda([this, Asset, bMissing]()
				{
					if (IsGenerating(*Asset))
					{
						return LOCTEXT("AssetBadgeGenerating", "Generating...");
					}
					return bMissing ? LOCTEXT("AssetBadgeMissing", "Not generated") : LOCTEXT("AssetBadgeLocal", "Local only");
				})
			]
		]);

	return TableRowWidget.ToSharedRef();
}

TSharedPtr<SWidget> STheatreAssetLibrary::CreateContextMenuWidget()
{
	// Only assets that are not on disk have anything to offer yet (Generate It / why it cannot be placed).
	const TArray<TSharedPtr<FTheatreAsset>> Selected = AssetTileView.IsValid() ? AssetTileView->GetSelectedItems() : TArray<TSharedPtr<FTheatreAsset>>();
	if (Selected.Num() > 0 && Selected[0].IsValid() && (Selected[0]->IsMissingOnDisk() || Selected[0]->IsLocalOnly()))
	{
		return MakeAssetActionMenu(Selected[0]);
	}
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

		// Nothing on disk to place: no drag at all (Handled, so the row does not start one either). The first item
		// decides, as everywhere below - OnDrop only ever places SelectedItems[0].
		if (SelectedItems.Num() > 0 && SelectedItems[0].IsValid()
			&& (SelectedItems[0]->IsMissingOnDisk() || SelectedItems[0]->IsLocalOnly()))
		{
			Notify(SelectedItems[0]->IsMissingOnDisk()
				? FText::Format(LOCTEXT("AssetDragMissing", "{0} has not been generated yet. Click it to generate it."), FText::FromString(SelectedItems[0]->Name))
				: FText::Format(LOCTEXT("AssetDragLocal", "{0} is only on this machine. Publish it to place it."), FText::FromString(SelectedItems[0]->Name)));
			return FReply::Handled();
		}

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
				const bool bIsKitItem = SS->IsBlockoutKitAsset(Item->Type, Item->Category, Item->DisplayName);

				// The drag visual reads Item->AssetPreview. A catalog row holds the fallback there (its
				// real thumbnail lives in the cache / the tile), so hand it the streamed one if it is
				// loaded. Looked up fresh at every drag start: the cache may have evicted it since.
				if (!bIsKitItem)
				{
					const TSharedPtr<FTheatreThumbnailCache, ESPMode::ThreadSafe> ThumbnailCache = SS->GetThumbnailCache();
					UTexture2D* Streamed = ThumbnailCache.IsValid() ? ThumbnailCache->Request(SS->ResolveThumbnailPath(*Item)) : nullptr;
					Item->AssetPreview = Streamed ? Streamed : SS->GetFallbackThumbnailTexture();
				}

				if (bIsKitItem)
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

void STheatreAssetLibrary::OnSearchKeywordCommitted(const FText&, ETextCommit::Type)
{
	//Just rebuild the asset view. Search keyword is accounted for there
	OnCategorySelected(CurrentCategory);
}

#undef LOCTEXT_NAMESPACE