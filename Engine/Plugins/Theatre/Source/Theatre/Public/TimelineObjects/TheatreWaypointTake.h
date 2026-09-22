// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "TheatreTakeBase.h"
#include "Animation/TheatreWaypointCurve.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreWaypointTake.generated.h"

class AActor;

/**
 * Take that moves a prim along a path of authored waypoints.
 *
 * The waypoints and the curve through them are authoring data and never reach USD. Playback drives
 * the prim from the curve; a capture worker records the resulting transforms, and only that baked
 * animation is written out.
 */
UCLASS()
class THEATRE_API UTheatreWaypointTake : public UTheatreTakeBase
{
	GENERATED_BODY()
	
	UTheatreWaypointTake();
	
protected:
	/* Array of sections in this take */
	UPROPERTY(EditAnywhere, Category="Takes|Waypoint")
	TArray<TInstancedStruct<FTheatreWaypointSection>> Sections;
	
public:
	// ~UTheatreTakeBase 
	virtual int32 GetNumSections() override;
	virtual int32 AddSection() override;
	virtual int32 GetTakeLength() override;
	
	virtual bool IsTakeEmpty() override;
	
	virtual void RemoveSection(int Index) override;
	virtual void BakeTake() override;
	virtual void SetCurrentSectionId(int32 NewSectionId) override;
	virtual void ForEachSection(TFunctionRef<void(const FTheatreSectionBase&)> Fn) const override;
	
	int GetSectionIndex(FStructView Section) const;
	/** Resolve a section's array index by its stable SectionId (INDEX_NONE if not found). */
	int32 GetSectionIndexById(const FGuid& Id) const;
	virtual FConstStructView GetSection(int32 Index) const override;
	virtual FStructView GetSectionMutable(int32 Index) override;
	
	virtual void Evaluate(FFrameNumber CurrentFrame) const override;
	
	virtual const FSlateBrush* GetIcon() const override;
	virtual FSlateColor GetIconColor() const override;

	virtual void WriteToUsd(pxr::UsdPrim& Prim) const override;

	virtual void RemoveAnimationPayload() override;
	
	// ~End UTheatreTakeBase

	// --- Waypoint authoring -------------------------------------------------------------------
	//
	// Every mutator rebuilds the section's cached curve, resizes the section to the new authored
	// duration, and broadcasts OnWaypointsChanged. Callers never edit the Waypoints array directly:
	// doing so would leave the curve and the section length describing an older path.

	/** Append a waypoint. Returns its index, or INDEX_NONE for an invalid section. */
	int32 AddWaypoint(int32 SectionIndex, const FVector& Location);

	/** Insert a waypoint at WaypointIndex, clamped into range. Returns the index used. */
	int32 InsertWaypoint(int32 SectionIndex, int32 WaypointIndex, const FVector& Location);

	void RemoveWaypoint(int32 SectionIndex, int32 WaypointIndex);

	void SetWaypointLocation(int32 SectionIndex, int32 WaypointIndex, const FVector& Location);

	/** Negative values leave the corresponding field untouched. */
	void SetWaypointTiming(int32 SectionIndex, int32 WaypointIndex, float TravelTimeToNext, float WaitTime);

	/** Persist the owning shot. SetWaypointLocation deliberately does not, so a drag can update the
	 *  curve every mouse-move without writing the shot asset each time; call this when the drag ends. */
	void SaveWaypoints();

	/** Read-only view of a section's waypoints; null for an invalid section. */
	const TArray<FTheatreWaypoint>* GetWaypoints(int32 SectionIndex) const;

	/** The section's cached curve, built on first use. Null for an invalid section. */
	const FTheatreWaypointCurve* GetCurve(int32 SectionIndex) const;

	/** Curve position for a timeline frame, in world space. Used by the capture worker so
	 *  recording reads the same value playback applies, independent of evaluation order. */
	FVector SampleCurveAtFrame(int32 SectionIndex, FFrameNumber Frame) const;

	/** Index of the section whose frame range covers Frame, or INDEX_NONE. */
	int32 FindSectionForFrame(FFrameNumber Frame) const;

	/** Subscribes to playback so a take that is active records while the timeline plays. */
	virtual void SetTakeActiveState(bool bNewActive) override;

	/** The USD-generated actor this take drives, or null if the stage has not produced one.
	 *  Note GetGeneratedComponent may resolve to a COLLAPSED PARENT prim's component, in which case
	 *  this is that parent's actor rather than this prim's. */
	AActor* ResolveTargetActor() const;

	/** Fires whenever any section's waypoints or timings change. */
	FSimpleMulticastDelegate OnWaypointsChanged;

protected:
	/** Drop a section's cached curve so the next read rebuilds it. */
	void InvalidateCurve(int32 SectionIndex);

	/** Rebuild the curve and re-apply the section's span. Does not save. */
	void RefreshSectionTiming(int32 SectionIndex);

	/** Size a section to the whole shot. Waypoint sections are never resized to the authored path
	 *  length - the curve clamps past its end, so the prim holds at the last waypoint. */
	void ApplyShotSpan(FTheatreWaypointSection& Section) const;

private:
	void HandlePlaybackStateChanged(ETheatrePlaybackState OldState, ETheatrePlaybackState NewState);

	FDelegateHandle PlaybackStateHandle;

	/** Curves keyed by SectionId rather than index, so adding or removing a section cannot
	 *  silently hand one section another's path. Transient - rebuilt on demand. */
	mutable TMap<FGuid, TSharedPtr<FTheatreWaypointCurve>> CurveCache;

};
