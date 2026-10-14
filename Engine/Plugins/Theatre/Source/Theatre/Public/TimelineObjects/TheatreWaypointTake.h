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

	/** Turn path-facing on or off for a section. Neither of these touches the curve - the path is
	 *  the same shape either way - so they mark dirty and broadcast without a rebuild. */
	void SetSectionAutoOrient(int32 SectionIndex, bool bAutoOrient);
	void SetSectionRotationOffset(int32 SectionIndex, const FRotator& RotationOffset);

	/**
	 * Write the owning shot to disk.
	 *
	 * NOT called per interaction. UTheatreShots::SaveShot goes through
	 * UEditorLoadingAndSavingUtils::SavePackages, which stalls for a beat and flashes a save dialog -
	 * once per waypoint nudge that is unusable. Authoring marks the package dirty instead
	 * (MarkWaypointsDirty) and the editor flushes once when the edit session ends.
	 */
	void SaveWaypoints();

	/** Mark the owning shot modified without writing it. The interactive path uses this. */
	void MarkWaypointsDirty();

	/**
	 * True while the authored path has not reached USD - a take never baked, or one edited since its
	 * last bake.
	 *
	 * Only inside that window does playback drive the prim from the curve and record it. Outside it
	 * the prim plays from the baked take like every other take in the shot, so the curve and the
	 * bake are never both driving the same prim.
	 */
	bool NeedsRecapture() const;

	/** Close the recapture window. Called once a COMPLETE bake has been written. */
	void MarkWaypointsBaked();

	/** Record a take file this take just authored: it becomes the current bake and joins the trail
	 *  a later eviction clears. */
	void RecordAuthoredTake(const FString& TakePath);

	/**
	 * A take file this take authored was renamed on disk: point every record of OldPath at NewPath.
	 *
	 * Both AuthoredTakePaths (private, so Python cannot reach it) and TakeFilePath are rewritten; a stale
	 * trail entry would otherwise survive the rename and make the next eviction ask for a path no layer
	 * lists. Paths compare normalized (forward slashes, case-insensitive on Windows) - the stored spelling
	 * is whatever the writer passed. Duplicates the rewrite creates are collapsed. Calls Modify() before the
	 * first change; does NOT save (the caller owns the package).
	 *
	 * @return true if anything changed.
	 */
	bool RetargetAuthoredTakePath(const FString& OldPath, const FString& NewPath);

	/**
	 * True when every frame of every authored path in this take was recorded.
	 *
	 * Coverage, not just an end frame: a pass that was stopped early, resumed from the middle, or
	 * skipped ahead leaves holes, and any hole means the bake does not yet describe the whole path.
	 * WasRecorded is asked per frame rather than handed a container so the caller keeps its own.
	 */
	bool IsCaptureComplete(TFunctionRef<bool(FFrameNumber)> WasRecorded) const;

	/** Read-only view of a section's waypoints; null for an invalid section. */
	const TArray<FTheatreWaypoint>* GetWaypoints(int32 SectionIndex) const;

	/** Read a section's path-facing settings. False for an invalid section. */
	bool GetSectionOrientation(int32 SectionIndex, bool& bOutAutoOrient, FRotator& OutRotationOffset) const;

	/** The section's cached curve, built on first use. Null for an invalid section. */
	const FTheatreWaypointCurve* GetCurve(int32 SectionIndex) const;

	/** Curve position for a timeline frame, in world space. Used by the capture worker so
	 *  recording reads the same value playback applies, independent of evaluation order. */
	FVector SampleCurveAtFrame(int32 SectionIndex, FFrameNumber Frame) const;

	/** Path-facing rotation for a timeline frame, read from the same curve playback uses.
	 *  False when the section is not auto-orienting or the path has no direction at that frame,
	 *  in which case the caller leaves the prim's rotation alone. */
	bool SampleRotationAtFrame(int32 SectionIndex, FFrameNumber Frame, FRotator& OutRotation) const;

	/** The same rotation, at the moment the prim sits on one waypoint. What the ghost previews, so
	 *  the preview and the recording can never disagree about where a waypoint points. */
	bool SampleRotationAtWaypoint(int32 SectionIndex, int32 WaypointIndex, FRotator& OutRotation) const;

	/** Index of the section whose frame range covers Frame, or INDEX_NONE. */
	int32 FindSectionForFrame(FFrameNumber Frame) const;

	/** Subscribes to playback so a take that is active records while the timeline plays. */
	virtual void SetTakeActiveState(bool bNewActive) override;

	/** Super's deactivation drops the playback subscription, so a removed take can never record
	 *  again; the broadcast then tears down any editing session still pointed at it. */
	virtual void OnRemovedFromShot() override;

	/** Fires when this take is removed from its shot. Anything editing it must stop. */
	FSimpleMulticastDelegate OnTakeRemoved;

	/** The USD-generated actor this take drives, or null if the stage has not produced one.
	 *  Note GetGeneratedComponent may resolve to a COLLAPSED PARENT prim's component, in which case
	 *  this is that parent's actor rather than this prim's. */
	AActor* ResolveTargetActor() const;

	/** Fires whenever any section's waypoints or timings change. */
	FSimpleMulticastDelegate OnWaypointsChanged;

protected:
	/** Path-facing rotation at a path time, offset applied. The one place that rule lives; both the
	 *  frame and waypoint samplers resolve their time and then come here. */
	bool ComposePathRotation(int32 SectionIndex, float Seconds, FRotator& OutRotation) const;

	/** Evict one take file from the shot's layout layer. */
	void EvictTakeSublayer(UTheatreShots* Shot, const FString& TakeToEvict);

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

	/** Authored edits that have not been baked. Persisted, because reopening a shot must not make a
	 *  stale bake look current. Defaults false so a take saved before this existed keeps playing
	 *  from the bake it already has. */
	UPROPERTY()
	bool bWaypointsDirtySinceBake = false;

	/**
	 * Every take file THIS take has authored and not yet evicted.
	 *
	 * TakeFilePath alone remembers one path, so a single eviction miss strands that file in the
	 * layout layer forever - unreachable, because nothing afterwards knows it is there. This list
	 * is what lets a later eviction clear the whole trail instead of the last step of it.
	 *
	 * Deliberately per-take rather than a scan of the layout layer for this prim's takes: the file
	 * path records the prim, not which take authored it, so a scan would unlist the OTHER takes'
	 * animation as well.
	 */
	UPROPERTY()
	TArray<FString> AuthoredTakePaths;

	/** Curves keyed by SectionId rather than index, so adding or removing a section cannot
	 *  silently hand one section another's path. Transient - rebuilt on demand. */
	mutable TMap<FGuid, TSharedPtr<FTheatreWaypointCurve>> CurveCache;

};
