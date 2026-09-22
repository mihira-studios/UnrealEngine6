// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 19/01/2026

#pragma once

#include "Widgets/Views/STreeView.h"
#include "Actors/TheatreActor.h"
#include "TheatreUsdStageVm.h"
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
class THEATRETIMELINE_API STimelineOutliner : public SCompoundWidget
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
	 * icon-sync plumbing. Superseded as the shot-load/eye-icon entry point by the static
	 * ActivateCameraForShot below (visibility + pilot + select, not just visibility) -- currently
	 * unused but kept as a standalone visibility-only utility. No-ops if the shot has no active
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

	/**
	 * Static, instance-free twin of MakeCameraActive/ActivateCameraAndPilot below: set Prim as
	 * Shot's active camera, enforce real scene visibility across every camera in Shot->ShotPrims
	 * to match (via Store->ResolveByPath, not an instance's cached ResolvedPrimIds -- there is no
	 * instance here), and pilot the viewport. The general Scene Outliner's own per-prim visibility
	 * button (STheatreUsdStageTreeView, TheatreEditor module) calls this directly for a shot camera
	 * instead of its normal raw Store->SetVisibility flip, specifically so that toggling a camera's
	 * visibility from EITHER outliner is the exact same write and the two eye icons can never show
	 * different answers for the same camera. No-ops if Shot is null or Prim isn't a camera prim
	 * Shot is tracking.
	 */
	static void ActivateCameraForShot(UTheatreShots* Shot, const FString& Prim);

	/**
	 * No-shot counterpart to ActivateCameraForShot: Shot Design mode still lets you pick a camera
	 * before ever entering a shot (nothing to make it "the active camera" OF, and no sibling
	 * cameras to enforce a one-visible invariant against), so this just makes Prim visible and
	 * pilots the viewport to it -- showing whatever that camera currently sees, at wherever the
	 * timeline scrub already has the stage's time set (piloting only locks the VIEW to the actor
	 * each tick; it does not touch time). Resolves the actor via the stage module directly
	 * (IUsdStageModule::GetUsdStageActor + GetGeneratedComponent), same as
	 * UTheatreShots::GetActiveCameraActor() does when a shot IS loaded, since there is no
	 * UTheatreShots here to ask. No-ops if Prim doesn't resolve to a live camera actor.
	 */
	static void PilotCameraByPrimPath(const FString& Prim);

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

	/**
	 * Fired on the shared VM store's selection channel (same channel STheatreOutliner's tree and
	 * the level viewport both publish to/consume from — ADR-06 §D). In Shot Design mode only
	 * (UTheatreStatics::IsShotDesignMode()), selecting a single camera prim is now equivalent to
	 * clicking that camera's eye icon: if a shot is loaded and tracking this prim, it runs
	 * ActivateCameraForShot (active camera + visibility invariant + pilot); if no shot is loaded
	 * (or this camera isn't in it yet), it runs PilotCameraByPrimPath instead (just show what the
	 * camera sees, no "active camera" bookkeeping since there is no shot to hold it). No-ops
	 * entirely in Set Design, so selecting a camera there still only does its existing gizmo/
	 * Details-panel job, unchanged.
	 */
	void HandleStoreSelectionChanged(const TArray<TheatreVm::FNodeId>& Ids, ESelectionSource Source);

	// Prim_List row click -> shared VM selection channel, mirroring how STheatreOutliner's tree
	// pushes its own clicks in. Without this, selecting a row here never reached the store at
	// all, so it could never drive HandleStoreSelectionChanged, the general outliner's tree
	// highlight, or the Details panel.
	void OnPrimListSelectionChanged(FName Prim, ESelectInfo::Type SelectType);

	// Shared core of MakeCameraActive (eye-icon click) and HandleStoreSelectionChanged (Shot
	// Design row selection) — set active camera, enforce the one-visible-camera invariant, pilot
	// the viewport. Kept as one place so the two entry points can never drift apart.
	void ActivateCameraAndPilot(const FString& Prim) const;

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
	FDelegateHandle StoreSelectionHandle;
	TMap<FName, TheatreVm::FNodeId> ResolvedPrimIds;

};
