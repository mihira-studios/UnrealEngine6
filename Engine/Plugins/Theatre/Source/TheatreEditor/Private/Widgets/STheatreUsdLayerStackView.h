// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "HAL/ThreadSafeBool.h"
#include "UObject/WeakObjectPtr.h"
#include "UsdWrappers/ForwardDeclarations.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"

class AUsdStageActor;
class ITableRow;
class STableViewBase;

/**
 * One row of the layer-stack tree: a single USD layer (the root layer or a layer sublayered into it),
 * plus the flags the debug view surfaces. This is a plain value snapshot rebuilt on every walk - it
 * does NOT hold a live FSdfLayer, so the tree never keeps USD layers alive past a refresh.
 */
struct FTheatreLayerStackNode
{
	/** Readable name: the layer's display name, else the identifier's filename. */
	FString DisplayName;
	/** Full layer identifier (real path, or "anon:..." for anonymous layers). Shown as the row tooltip. */
	FString Identifier;

	bool bIsRoot = false;			// the stage root layer (top of the stack)
	bool bIsEditTarget = false;		// the stage's current edit target layer
	bool bIsAnonymous = false;		// in-memory / anonymous layer (no on-disk path)
	bool bIsMuted = false;			// muted on the layer
	bool bIsPlaceholder = false;	// synthetic "(no stage)" row, not a real layer

	TArray<TSharedPtr<FTheatreLayerStackNode>> Children;
};

/**
 * Debug/inspection panel that visualizes the CURRENT UsdStage's layer stack as a tree: the root layer
 * and every layer sublayered into it, in composition order/hierarchy. Built for programmers verifying
 * layer composition live (e.g. whether sq01_scene_clips gets sublayered into sq01_scene on Shot Design
 * entry).
 *
 * Data source: the AUsdStageActor's IN-MEMORY stage (AUsdStageActor::GetUsdStage()). It walks
 * FUsdStage::GetRootLayer() -> FSdfLayer::GetSubLayerPaths() recursively, resolving each sublayer path
 * against its parent (FSdfLayerUtils::SdfComputeAssetPathRelativeToLayer + FSdfLayer::FindOrOpen),
 * mirroring the engine's own USDLayersViewModel walk (including its ancestor cycle-guard).
 *
 * Live update: subscribes to the stage actor's OnStageChanged / OnPrimChanged / OnActorDestroyed events
 * (the same hooks STheatreOutliner uses to stay live) and the static AUsdStageActor::OnActorLoaded. Those
 * only mark the view dirty; the actual re-walk happens on a low-frequency (~1s) game-thread ticker, which
 * ALSO diffs a signature of the layer stack every poll and rebuilds if it changed. The poll is a safety
 * net: the Shot Design sublayer edit is driven out-of-band through a Python command
 * (UTheatreStatics::EnterShotDesign), and whether that fires an actor-translated USD change notice is not
 * something we can verify here - so the view does not rely on the delegate alone. A manual Refresh button
 * forces an immediate re-walk.
 */
class STheatreUsdLayerStackView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreUsdLayerStackView)
		{
		}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreUsdLayerStackView() override;

private:
	// --- Stage actor discovery & delegate binding (mirrors STheatreOutliner) --------------------
	AUsdStageActor* FindStageActor() const;
	void BindToStageActor(AUsdStageActor* InActor);
	void ClearStageActorDelegates();
	void HandleStageActorLoaded(AUsdStageActor* InActor);

	// --- Layer-stack walk & refresh -------------------------------------------------------------
	/** Walk the current stage's layer stack into a fresh node tree. Empty (or a placeholder) if no stage. */
	TArray<TSharedPtr<FTheatreLayerStackNode>> BuildNodes(AUsdStageActor* InActor) const;
	/** Cheap order-preserving signature of a node tree, used to skip no-op refreshes on the poll. */
	static FString SignatureOf(const TArray<TSharedPtr<FTheatreLayerStackNode>>& Nodes);
	/** Re-walk immediately and repaint the tree (manual Refresh button + actor (re)bind). */
	void RefreshNow();
	/** Low-frequency poll: rebinds if the actor changed, rebuilds if dirty or the signature changed. */
	bool TickPoll(float DeltaTime);
	/** Recursively expand every node so the whole hierarchy is visible (it's an inspection tool). */
	void ExpandAll();

	// --- STreeView callbacks --------------------------------------------------------------------
	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FTheatreLayerStackNode> Item, const TSharedRef<STableViewBase>& OwnerTable);
	void OnGetChildren(TSharedPtr<FTheatreLayerStackNode> Item, TArray<TSharedPtr<FTheatreLayerStackNode>>& OutChildren);

private:
	TSharedPtr<STreeView<TSharedPtr<FTheatreLayerStackNode>>> TreeView;
	TArray<TSharedPtr<FTheatreLayerStackNode>> RootNodes;

	/** Weakly held so the panel never keeps a destroyed stage actor alive. */
	TWeakObjectPtr<AUsdStageActor> BoundStageActor;

	FDelegateHandle OnActorLoadedHandle;	// static AUsdStageActor::OnActorLoaded
	FDelegateHandle OnStageChangedHandle;
	FDelegateHandle OnPrimChangedHandle;
	FDelegateHandle OnActorDestroyedHandle;

	FTSTicker::FDelegateHandle PollTickerHandle;

	/** Set by the (possibly off-thread) USD change delegates; consumed on the game-thread poll. */
	FThreadSafeBool bNeedsRebuild{true};

	/** Last painted layer-stack signature, so the poll only repaints on an actual change. */
	FString LastSignature;
};
