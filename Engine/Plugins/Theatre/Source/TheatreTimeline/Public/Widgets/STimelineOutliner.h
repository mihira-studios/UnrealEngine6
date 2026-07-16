// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 19/01/2026

#pragma once

#include "Widgets/Views/STreeView.h"
#include "Actors/TheatreActor.h"

class UTheatreShots;
class UTheatreTakeBase;
class STimelineTrackArea;
class SScrollBox;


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
	
	TSharedRef<ITableRow> OnGenerateRow(FName Prim, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<ITableRow> OnGenerateTakeRow(TObjectPtr<UTheatreTakeBase> Take, const TSharedRef<STableViewBase>& OwnerTable);

	FReply OnAddTake(FString Prim);
	void CreateTakeOfType(FString Prim, TSubclassOf<UTheatreTakeBase> TakeType, bool bIsCamera = false);

	FReply MakeCameraActive(FString Prim) const;
	const FSlateBrush* GetActiveIcon(FString Prim) const;
	TSharedRef<SWidget> CreatePrimRowWidget(const FString& Prim);
	TSharedRef<SWidget> CreateTakeRowWidgets(const FString& Prim);
	
	void BuildPrimList();
	void SetFilter(EPrimFiltersType PrimFilter);
	EPrimFiltersType GetFilter() const { return PrimFilter; }

protected:

	void OnPrimAdded(FName Prim);
	void OnPrimRemoved(FName Prim);

	void OnTrackAreaScrolled(const FPointerEvent& PointerEvent) const;
	void OnTakesMapUpdated();
	
protected:

	TArray<FName> Prims;
	TWeakObjectPtr<UTheatreShots> Shot;
	TSharedPtr<STimelineTrackArea> TrackArea;
	TSharedPtr<SScrollBox> ScrollBox;
	
	TSharedPtr<SListView<FName>> Prim_List;
	TMap<FName, TSharedPtr<SListView<TObjectPtr<UTheatreTakeBase>>>> Take_Lists;
	
	EPrimFiltersType PrimFilter = EPrimFiltersType::None;
	
};
