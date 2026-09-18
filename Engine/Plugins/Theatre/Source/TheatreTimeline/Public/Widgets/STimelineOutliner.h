// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 19/01/2026

#pragma once

#include "Widgets/Views/STreeView.h"
#include "Actors/TheatreActor.h"
#include "TheatreVmTypes.h"

class UTheatreShots;
class UTheatreTakeBase;
class STimelineTrackArea;
class SScrollBox;
class FTheatreUsdStageVm;
class FTheatreVmBinding;


enum EPrimFiltersType
{
	None, Actor, Camera
};


/*
 *Outliner widget for timeline that lists all takes and prims as rows
 */
class STimelineOutliner : public SCompoundWidget
{
public:
	
	SLATE_BEGIN_ARGS(STimelineOutliner){}

	SLATE_END_ARGS()
	
	void Construct(FArguments Args, const TSharedPtr<STimelineTrackArea>& TrackArea);
	virtual ~ STimelineOutliner() override;

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	TSharedRef<ITableRow> OnGenerateRow(FName Prim, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<ITableRow> OnGenerateTakeRow(TObjectPtr<UTheatreTakeBase> Take, const TSharedRef<STableViewBase>& OwnerTable);

	FReply OnAddTake(FString Prim);
	void CreateTakeOfType(FString Prim, TSubclassOf<UTheatreTakeBase> TakeType, bool bIsCamera = false);

	FReply MakeCameraActive(FString Prim) const;

	/**
	 * Per explicit user request, ties the shot's "active camera" state to REAL scene visibility: the
	 * active camera's prim is made visible and every OTHER camera prim registered in this shot
	 * (Shot->ShotPrims) is made invisible, via Store->SetVisibility -- the Scene Outliner's own eye
	 * icon reads the exact same store snapshot, so it picks this up automatically with no separate
	 * icon-sync plumbing. Called both from MakeCameraActive (an explicit click) and once from
	 * Construct() (so the invariant is (re)applied whenever this outliner is rebuilt for a freshly
	 * loaded/switched shot, or when entering Shot Design mode). No-ops if the shot has no active
	 * camera set yet, or if ResolvedPrimIds/Store aren't ready.
	 */
	void EnforceActiveCameraVisibility() const;
	FReply OnOpenCameraConsole(FString Prim) const;
	const FSlateBrush* GetActiveIcon(FString Prim) const;
	TSharedRef<SWidget> CreatePrimRowWidget(const FString& Prim);
	/** Public so STheatreTimeline's header "Take" breadcrumb dropdown can reuse it directly for the
	 *  console-filtered camera's takes list (select/activate + delete per row, both already built
	 *  into SOutlinerTakeRow) -- this class does not itself put it behind any popup any more. */
	TSharedRef<SWidget> CreateTakeRowWidgets(const FString& Prim);

	void BuildPrimList();
	void SetFilter(EPrimFiltersType PrimFilter);
	EPrimFiltersType GetFilter() const { return PrimFilter; }

protected:

	void OnPrimAdded(FName Prim);
	void OnPrimRemoved(FName Prim);

	void OnTrackAreaScrolled(const FPointerEvent& PointerEvent) const;
	void OnTakesMapUpdated();

	// Fired on the shared VM store's binding whenever a batch lands. This panel is a flat-list,
	// no-hierarchy consumer (ADR-06 §C): its row set comes from Shot->ShotPrims, not the tree, so
	// it only cares about batches that can change liveness/identity/name of prims it already
	// holds - rebuild+refresh on those, ignore everything else (e.g. FieldsChanged, NodeAdded).
	void HandleStoreBatch(const TheatreVm::FBatch& Batch);

protected:

	TArray<FName> Prims;
	TWeakObjectPtr<UTheatreShots> Shot;
	TSharedPtr<STimelineTrackArea> TrackArea;
	TSharedPtr<SScrollBox> ScrollBox;

	TSharedPtr<SListView<FName>> Prim_List;
	TMap<FName, TSharedPtr<SListView<TObjectPtr<UTheatreTakeBase>>>> Take_Lists;

	EPrimFiltersType PrimFilter = EPrimFiltersType::None;

	/**
	 * Non-empty while the Camera Console is open: the prim path FTheatreCameraConsoleModule::
	 * GetOpenConsoleCameraPrimPath() reports, which BuildPrimList() then uses to show ONLY that one
	 * camera's row (everything else -- other cameras, all characters/props -- is hidden for the
	 * duration). Kept in sync by Tick() polling the module every frame (there is no open/close
	 * CHANGE delegate on it, same reasoning as FTheatreCameraConsoleModule's own
	 * WatchForConsoleClose ticker) -- cheap (a string compare) since it only acts when the value
	 * actually changes. Empty again the instant the console closes, which is what un-filters the
	 * list and restores the normal per-row buttons/inline-expand behavior with no separate
	 * "restore" step needed.
	 */
	FString ConsoleFilterPrimPath;

	// --- VM store consumption (migration step 7, ADR-06 §C) ---
	// Store reads replace direct GetPrimAtPath/IsCameraPrim stage reads; Binding is this panel's
	// own RAII handle (Store->CreateBinding), destroyed with the widget. ResolvedPrimIds resolves
	// each Shot->ShotPrims path to a store FNodeId exactly ONCE (on first sighting) and holds it -
	// IDs survive renames/moves (ADR-03) where paths don't, so re-reading FindNode(Id) on a later
	// batch is how a row picks up an ancestor rename live without re-resolving by (now-stale) path.
	TSharedPtr<FTheatreUsdStageVm> Store;
	TSharedPtr<FTheatreVmBinding> Binding;
	FDelegateHandle StoreBatchHandle;
	TMap<FName, TheatreVm::FNodeId> ResolvedPrimIds;

};
