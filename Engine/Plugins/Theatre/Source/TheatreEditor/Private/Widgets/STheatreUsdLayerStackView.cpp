// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/STheatreUsdLayerStackView.h"

#include "FTheatreAppStyle.h"

#include "Editor.h"
#include "EngineUtils.h"
#include "Misc/Paths.h"
#include "USDStageActor.h"

#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/UsdStage.h"

#include "Styling/AppStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SExpanderArrow.h"
#include "Widgets/Views/STableRow.h"

#include "Widgets/STheatreIconButton.h"

#define LOCTEXT_NAMESPACE "STheatreUsdLayerStackView"

namespace
{
	// Poll cadence for the layer-stack diff. Slow on purpose: the walk is cheap (a handful of already-
	// loaded layers, FindOrOpen is a registry cache hit), and this is a background inspection tool, not
	// a hot path. It exists so the Shot Design sublayer edit surfaces within ~1s even if the out-of-band
	// Python edit does not fire an actor-translated USD change notice (see the header's "Live update" note).
	constexpr float LayerStackPollInterval = 1.0f;

	// Dimmed text for muted / anonymous layers, so they read as de-emphasized in the tree.
	const FLinearColor MutedTextColor = FLinearColor(0.55f, 0.55f, 0.55f, 1.0f);
}

void STheatreUsdLayerStackView::Construct(const FArguments& InArgs)
{
	// clang-format off
	ChildSlot
	[
		SNew(SBorder)
		.Padding(6.f)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
		[
			SNew(SVerticalBox)

			// Header row: title + Refresh
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 6.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("LayerStackTitle", "USD Layer Stack"))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary")))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STheatreIconButton)
					.bFlat(true)
					.CornerRadius(5.f)
					.Icon(FAppStyle::GetBrush("Icons.Refresh"))
					.Height(26.f)
					.Width(90.f)
					.Label(LOCTEXT("LayerStackRefresh", "Refresh"))
					.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
					.OnClicked_Lambda([this]()
					{
						RefreshNow();
						return FReply::Handled();
					})
				]
			]

			// The tree itself
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				SNew(SBorder)
				.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.TakeOutliner.Background"))
				[
					SAssignNew(TreeView, STreeView<TSharedPtr<FTheatreLayerStackNode>>)
					.TreeItemsSource(&RootNodes)
					.OnGenerateRow(this, &STheatreUsdLayerStackView::OnGenerateRow)
					.OnGetChildren(this, &STheatreUsdLayerStackView::OnGetChildren)
					.SelectionMode(ESelectionMode::Single)
				]
			]
		]
	];
	// clang-format on

	// Catch stage-actor (re)creation, exactly as STheatreOutliner does (TheatreOutliner.cpp:131).
	OnActorLoadedHandle = AUsdStageActor::OnActorLoaded.AddSP(SharedThis(this), &STheatreUsdLayerStackView::HandleStageActorLoaded);

	// Bind to whatever stage actor already exists, then do the first walk.
	BindToStageActor(FindStageActor());
	RefreshNow();

	// Low-frequency safety-net poll (see header). Game-thread ticker.
	PollTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateSP(this, &STheatreUsdLayerStackView::TickPoll), LayerStackPollInterval);
}

STheatreUsdLayerStackView::~STheatreUsdLayerStackView()
{
	if (PollTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(PollTickerHandle);
	}
	AUsdStageActor::OnActorLoaded.Remove(OnActorLoadedHandle);
	ClearStageActorDelegates();
}

AUsdStageActor* STheatreUsdLayerStackView::FindStageActor() const
{
	// Mirror of the switch handler's discovery (TheatreEditor.cpp:671): first AUsdStageActor in the
	// editor world. Guarded because the editor world may not exist yet when the window first opens.
	if (!GEditor)
	{
		return nullptr;
	}
	UWorld* World = GEditor->GetEditorWorldContext().World();
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<AUsdStageActor> It(World); It; ++It)
	{
		return *It;
	}
	return nullptr;
}

void STheatreUsdLayerStackView::BindToStageActor(AUsdStageActor* InActor)
{
	if (BoundStageActor.Get() == InActor)
	{
		return;
	}

	ClearStageActorDelegates();
	BoundStageActor = InActor;

	if (InActor)
	{
		// These delegates (OnPrimChanged in particular) can fire from TBB worker threads while the
		// game thread rebinds or destroys this widget, and multicast Remove() (ClearStageActorDelegates)
		// is not synchronized against an in-flight Broadcast(). Capture a weak pointer instead of raw
		// 'this' and pin it in the callback: a racing/late fire then no-ops on Pin() failure instead of
		// writing through a dangling pointer, and a successful pin keeps the widget alive for the write.
		// bNeedsRebuild itself is an FThreadSafeBool, so the pinned write is safe from any thread.
		TWeakPtr<STheatreUsdLayerStackView> WeakThis = SharedThis(this);

		// Full stage swap (Open Scene / Refresh Stage / SetRootLayer). Marks dirty; the poll rebuilds.
		OnStageChangedHandle = InActor->OnStageChanged.AddLambda([WeakThis]()
		{
			if (TSharedPtr<STheatreUsdLayerStackView> PinnedThis = WeakThis.Pin())
			{
				PinnedThis->bNeedsRebuild = true;
			}
		});

		// Per-prim resync. A sublayer insertion authored on the in-memory stack resyncs the pseudo-root,
		// so this is the delegate most likely to fire on Shot Design entry IF the edit is seen in-process.
		OnPrimChangedHandle = InActor->OnPrimChanged.AddLambda([WeakThis](const FString&, bool)
		{
			if (TSharedPtr<STheatreUsdLayerStackView> PinnedThis = WeakThis.Pin())
			{
				PinnedThis->bNeedsRebuild = true;
			}
		});

		OnActorDestroyedHandle = InActor->OnActorDestroyed.AddLambda([WeakThis]()
		{
			if (TSharedPtr<STheatreUsdLayerStackView> PinnedThis = WeakThis.Pin())
			{
				PinnedThis->bNeedsRebuild = true;
			}
		});
	}

	bNeedsRebuild = true;
}

void STheatreUsdLayerStackView::ClearStageActorDelegates()
{
	if (AUsdStageActor* Actor = BoundStageActor.Get())
	{
		Actor->OnStageChanged.Remove(OnStageChangedHandle);
		Actor->OnPrimChanged.Remove(OnPrimChangedHandle);
		Actor->OnActorDestroyed.Remove(OnActorDestroyedHandle);
	}
	OnStageChangedHandle.Reset();
	OnPrimChangedHandle.Reset();
	OnActorDestroyedHandle.Reset();
}

void STheatreUsdLayerStackView::HandleStageActorLoaded(AUsdStageActor* InActor)
{
	BindToStageActor(InActor);
	RefreshNow();
}

TArray<TSharedPtr<FTheatreLayerStackNode>> STheatreUsdLayerStackView::BuildNodes(AUsdStageActor* InActor) const
{
	TArray<TSharedPtr<FTheatreLayerStackNode>> Result;

	UE::FUsdStage Stage = InActor ? InActor->GetUsdStage() : UE::FUsdStage();
	if (!Stage)
	{
		TSharedPtr<FTheatreLayerStackNode> Placeholder = MakeShared<FTheatreLayerStackNode>();
		Placeholder->DisplayName = TEXT("(no USD stage open)");
		Placeholder->bIsPlaceholder = true;
		Result.Add(Placeholder);
		return Result;
	}

	UE::FSdfLayer RootLayer = Stage.GetRootLayer();
	if (!RootLayer)
	{
		return Result;
	}

	const UE::FSdfLayer EditTarget = Stage.GetEditTarget();
	const FString EditTargetId = EditTarget ? EditTarget.GetIdentifier() : FString();

	// Recursive walk mirroring the engine's USDLayersViewModel::FillChildren (USDLayersViewModel.cpp:100-126):
	// resolve each authored sublayer path against its parent, guarding against cycles via the ancestor set.
	TFunction<TSharedPtr<FTheatreLayerStackNode>(const UE::FSdfLayer&, TSet<FString>&, bool)> WalkLayer;
	WalkLayer = [&](const UE::FSdfLayer& Layer, TSet<FString>& Ancestors, bool bIsRoot) -> TSharedPtr<FTheatreLayerStackNode>
	{
		TSharedPtr<FTheatreLayerStackNode> Node = MakeShared<FTheatreLayerStackNode>();

		const FString Identifier = Layer.GetIdentifier();
		FString DisplayName = Layer.GetDisplayName();
		if (DisplayName.IsEmpty())
		{
			DisplayName = FPaths::GetCleanFilename(Identifier);
		}
		if (DisplayName.IsEmpty())
		{
			DisplayName = Identifier;
		}

		Node->DisplayName = DisplayName;
		Node->Identifier = Identifier;
		Node->bIsRoot = bIsRoot;
		Node->bIsAnonymous = Layer.IsAnonymous();
		Node->bIsMuted = Layer.IsMuted();
		Node->bIsEditTarget = !EditTargetId.IsEmpty() && Identifier.Equals(EditTargetId, ESearchCase::IgnoreCase);

		Ancestors.Add(Identifier);

		for (const FString& SubLayerPath : Layer.GetSubLayerPaths())
		{
			const FString ResolvedId = UE::FSdfLayerUtils::SdfComputeAssetPathRelativeToLayer(Layer, *SubLayerPath);

			// Skip a sublayer that points back at an ancestor - prevents infinite recursion.
			if (Ancestors.Contains(ResolvedId))
			{
				continue;
			}

			UE::FSdfLayer SubLayer = UE::FSdfLayer::FindOrOpen(*ResolvedId);
			if (SubLayer)
			{
				Node->Children.Add(WalkLayer(SubLayer, Ancestors, /*bIsRoot*/ false));
			}
			else
			{
				// Authored but unresolvable (missing file / bad path). Surface it rather than hide it -
				// this is a debug tool and a dangling sublayer is exactly the kind of thing to see.
				TSharedPtr<FTheatreLayerStackNode> Missing = MakeShared<FTheatreLayerStackNode>();
				Missing->DisplayName = FString::Printf(TEXT("%s  (unresolved)"), *FPaths::GetCleanFilename(ResolvedId));
				Missing->Identifier = ResolvedId;
				Node->Children.Add(Missing);
			}
		}

		Ancestors.Remove(Identifier);
		return Node;
	};

	TSet<FString> Ancestors;
	Result.Add(WalkLayer(RootLayer, Ancestors, /*bIsRoot*/ true));
	return Result;
}

FString STheatreUsdLayerStackView::SignatureOf(const TArray<TSharedPtr<FTheatreLayerStackNode>>& Nodes)
{
	FString Sig;
	TFunction<void(const TSharedPtr<FTheatreLayerStackNode>&, int32)> Append;
	Append = [&](const TSharedPtr<FTheatreLayerStackNode>& Node, int32 Depth)
	{
		if (!Node.IsValid())
		{
			return;
		}
		// Order + identifier + the flags the view distinguishes. Any composition change moves this.
		Sig += FString::Printf(TEXT("%d|%s|%d%d%d;"),
			Depth, *Node->Identifier, Node->bIsEditTarget ? 1 : 0, Node->bIsMuted ? 1 : 0, Node->bIsAnonymous ? 1 : 0);
		for (const TSharedPtr<FTheatreLayerStackNode>& Child : Node->Children)
		{
			Append(Child, Depth + 1);
		}
	};
	for (const TSharedPtr<FTheatreLayerStackNode>& Root : Nodes)
	{
		Append(Root, 0);
	}
	return Sig;
}

void STheatreUsdLayerStackView::RefreshNow()
{
	AUsdStageActor* Actor = FindStageActor();
	if (Actor != BoundStageActor.Get())
	{
		BindToStageActor(Actor);
	}

	RootNodes = BuildNodes(Actor);
	LastSignature = SignatureOf(RootNodes);
	bNeedsRebuild = false;

	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
		ExpandAll();
	}
}

bool STheatreUsdLayerStackView::TickPoll(float /*DeltaTime*/)
{
	AUsdStageActor* Actor = FindStageActor();
	if (Actor != BoundStageActor.Get())
	{
		BindToStageActor(Actor);	// sets bNeedsRebuild
	}

	TArray<TSharedPtr<FTheatreLayerStackNode>> NewNodes = BuildNodes(Actor);
	const FString NewSignature = SignatureOf(NewNodes);

	if (bNeedsRebuild || NewSignature != LastSignature)
	{
		RootNodes = MoveTemp(NewNodes);
		LastSignature = NewSignature;
		bNeedsRebuild = false;

		if (TreeView.IsValid())
		{
			TreeView->RequestTreeRefresh();
			ExpandAll();
		}
	}

	return true; // keep ticking
}

void STheatreUsdLayerStackView::ExpandAll()
{
	if (!TreeView.IsValid())
	{
		return;
	}
	TFunction<void(const TSharedPtr<FTheatreLayerStackNode>&)> Expand;
	Expand = [&](const TSharedPtr<FTheatreLayerStackNode>& Node)
	{
		if (!Node.IsValid())
		{
			return;
		}
		TreeView->SetItemExpansion(Node, true);
		for (const TSharedPtr<FTheatreLayerStackNode>& Child : Node->Children)
		{
			Expand(Child);
		}
	};
	for (const TSharedPtr<FTheatreLayerStackNode>& Root : RootNodes)
	{
		Expand(Root);
	}
}

TSharedRef<ITableRow> STheatreUsdLayerStackView::OnGenerateRow(
	TSharedPtr<FTheatreLayerStackNode> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	using FRow = STableRow<TSharedPtr<FTheatreLayerStackNode>>;
	TSharedRef<FRow> Row = SNew(FRow, OwnerTable);

	// Assemble the label: name + inline tags for the states this view calls out.
	FString Label = Item.IsValid() ? Item->DisplayName : FString();
	if (Item.IsValid() && !Item->bIsPlaceholder)
	{
		if (Item->bIsRoot)
		{
			Label += TEXT("  [root]");
		}
		if (Item->bIsEditTarget)
		{
			Label += TEXT("  [edit target]");
		}
		if (Item->bIsMuted)
		{
			Label += TEXT("  [muted]");
		}
		if (Item->bIsAnonymous)
		{
			Label += TEXT("  [anonymous]");
		}
	}

	// Edit target stands out (accent); muted/anonymous are dimmed; everything else default.
	FSlateColor TextColor = FSlateColor::UseForeground();
	if (Item.IsValid() && Item->bIsEditTarget)
	{
		TextColor = FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"));
	}
	else if (Item.IsValid() && (Item->bIsMuted || Item->bIsAnonymous))
	{
		TextColor = FSlateColor(MutedTextColor);
	}

	FString Tooltip;
	if (Item.IsValid())
	{
		Tooltip = Item->Identifier.IsEmpty() ? Item->DisplayName : Item->Identifier;
	}

	Row->SetContent(
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SExpanderArrow, Row)
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Label))
			.ColorAndOpacity(TextColor)
			.ToolTipText(FText::FromString(Tooltip))
		]
	);

	return Row;
}

void STheatreUsdLayerStackView::OnGetChildren(
	TSharedPtr<FTheatreLayerStackNode> Item, TArray<TSharedPtr<FTheatreLayerStackNode>>& OutChildren)
{
	if (Item.IsValid())
	{
		OutChildren = Item->Children;
	}
}

#undef LOCTEXT_NAMESPACE
