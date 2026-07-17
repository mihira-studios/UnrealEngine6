// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "UsdWrappers/ForwardDeclarations.h"
#include "Widgets/SCompoundWidget.h"

class AUsdStageActor;

namespace UE
{
	class FUsdPrim;
	class FSdfPath;
}

// Delegate signature: fires whenever the Theatre outliner's actor selection changes.
// Passes the full set of currently selected actors (empty set = nothing selected).
DECLARE_MULTICAST_DELEGATE_OneParam(FOnTheatreSelectionChanged, const TSet<AActor*>& /*NewSelection*/);

#if USE_USD_SDK
/**
 * 
 */
class THEATREEDITOR_API STheatreOutliner : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreOutliner)
		{
		}

	SLATE_END_ARGS()

	virtual ~STheatreOutliner() override;

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs);

	// Attaches to a new stage actor
	void AttachToStageActor(AUsdStageActor* InUsdStageActor);
	AUsdStageActor* GetStageActor() const;

	// Layer Selection. Handle it separately.
	//TArray<UE::FSdfLayer> GetSelectedLayers() const;
	//void SetSelectedLayers(const TArray<UE::FSdfLayer>& NewSelection) const;

	TArray<UE::FUsdPrim> GetSelectedPrims() const;
	void SetSelectedPrims(const TArray<UE::FUsdPrim>& NewSelection) const;

	FString GetSelectedPrimPath() const { return SelectedPrimPath; }

	// Count of prims with a transform (Xformable schema — the UE-actor equivalent), not a
	// flat count of every prim. Cached; recomputed only on a full tree refresh (see
	// OnSlateTick), not every Slate tick. Backs the Outliner header's object-count subtitle.
	int32 GetPrimCount() const { return CachedPrimCount; }
	
	TSet<AActor*> GetCurrentlySelectedActors() const { return CurrentlySelectedActors; }
	
	// ------------------------------------------------------------------
	// Broadcast whenever CurrentlySelectedActors changes.
	// Bind to this from TheatreEditor to drive the Details Panel.
	// ------------------------------------------------------------------
	FOnTheatreSelectionChanged OnTheatreSelectionChanged;

protected:
	void SetupStageActorDelegates();
	void ClearStageActorDelegates();
	
	void RequestFullRefresh();
	void OnSlateTick(float Time);

	void OnViewportSelectionChanged(UObject* NewSelection);
	void OnPrimSelectionChanged(const TArray<FString>& PrimPath);

	// Recurses the live USD stage from the pseudo-root, counting prims with a transform.
	// USD-native (not the lazily-built Slate tree) so collapsed rows don't undercount it.
	int32 ComputePrimCount() const;

	UE::FUsdStageWeak GetCurrentStage() const;

	AUsdStageActor* GetStageActorOrCDO() const;

protected:
	TSharedPtr<class STheatreUsdStageTreeView> UsdStageTreeView;

	FDelegateHandle OnActorLoadedHandle;
	FDelegateHandle OnActorDestroyedHandle;
	FDelegateHandle OnStageActorPropertyChangedHandle;
	FDelegateHandle OnStageChangedHandle;
	//FDelegateHandle OnStageEditTargetChangedHandle;
	FDelegateHandle OnPrimChangedHandle;
	//FDelegateHandle OnSdfLayersChangedHandle;
	//FDelegateHandle OnSdfLayerDirtinessChangedHandle;
	FDelegateHandle OnViewportSelectionChangedHandle;

	FString SelectedPrimPath;

	TSet<AActor*> CurrentlySelectedActors;

	int32 CachedPrimCount = 0;

	// True while we're in the middle of setting the viewport selection from prim selection
	bool bUpdatingViewportSelection = false;

	// True while we're in the middle of setting the prim selection from viewport selection
	bool bUpdatingPrimSelection = false
	;

	// We use our own bool to track engine exit because we use some tickers to delay work onto the next frame,
	// and during engine shutdown its possible for this delayed work to run *before* IsEngineExitRequested() actually
	// turns true, so we can't check it.
	// If that work continues (and triggers its slate updates and so on), we can run into crashes as we're
	// trying to render slate as the engine shuts down.
	// This bool is set on GEditor->OnEditorClose(), which happens earlier in the shutdown process, and can be used
	// to let our ticker lambdas gracefully early out during those shutdown scenarios.
	bool bEditorisShuttingDown = false;
	FDelegateHandle OnEditorCloseHandle;

private:
	AUsdStageActor* UsdStageActor = nullptr;
};

#endif