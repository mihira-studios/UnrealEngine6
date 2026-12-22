// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "TheatreTakeBase.h"
#include "Animation/TheatreWaypointCurve.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreWaypointTake.generated.h"

class AActor;
class FWaypointCaptureWorker;

/**
 * Take that moves a prim along a path of authored waypoints.
 *
 * The waypoints and the curve through them are authoring data and never reach USD. Playback drives
 * the prim from the curve; a capture worker records the resulting transforms, and only that baked
 * animation is written out.
 *
 * Only the active take is composed, evaluated, edited and recorded. An inactive take can be
 * previewed from its waypoints (UTheatreTimeline::SetPreviewTake) but refuses every edit.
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

	/** Slice C2 read half: the authoring payload (waypoints, orientation, dirty flag; doc 112 section 2.5) this take
	 *  was read with, carried unread - its JSON layout is defined by the uasset exporter (slice C1), so a take built
	 *  from USD shows its bake and sections but no path yet. Empty for every take not built from the sidecar. */
	const FString& GetSceneDataWaypointPayload() const { return SceneDataWaypointPayload; }
	int32 GetSceneDataWaypointPayloadVersion() const { return SceneDataWaypointPayloadVersion; }

	/** Every take file this take has authored and not evicted (AuthoredTakePaths), as stored. Read by the scene-format
	 *  2 -> 3 uasset exporter (slice C1). */
	const TArray<FString>& GetAuthoredTakePaths() const { return AuthoredTakePaths; }

protected:
	/** Sections (frames only, no waypoints), AuthoredTakePaths and the unread payload (GetSceneDataWaypointPayload). */
	virtual void RestoreSceneDataSections(const FTheatreSceneDataTake& Record, float FrameRate) override;

public:

	// --- Waypoint authoring -------------------------------------------------------------------
	//
	// Every mutator rebuilds the section's cached curve, resizes the section to the new authored
	// duration, and broadcasts OnWaypointsChanged. Callers never edit the Waypoints array directly:
	// doing so would leave the curve and the section length describing an older path.
	//
	// Every mutator, section add/remove included, is refused while the take is inactive.

	/** Whether edits are accepted - only while the take is active. */
	bool IsEditable() const { return IsTakeActive(); }

	/** Whether this take is the timeline's preview take - evaluated in place of the active take. */
	bool IsPreviewed() const;

	/** Append a waypoint. Returns its index, or INDEX_NONE for an invalid section. */
	int32 AddWaypoint(int32 SectionIndex, const FVector& Location);

	/** Insert a waypoint at WaypointIndex, clamped into range. Returns the index used. */
	int32 InsertWaypoint(int32 SectionIndex, int32 WaypointIndex, const FVector& Location);

	/**
	 * Insert a waypoint partway along the leg leaving waypoint LegIndex. The leg's travel time is
	 * shared between the two new legs by LegAlpha (0..1 of its length), so the prim keeps its
	 * speed and the path its overall timing. Returns the new waypoint's index, or INDEX_NONE.
	 */
	int32 SplitLeg(int32 SectionIndex, int32 LegIndex, const FVector& Location, float LegAlpha);

	void RemoveWaypoint(int32 SectionIndex, int32 WaypointIndex);

	void SetWaypointLocation(int32 SectionIndex, int32 WaypointIndex, const FVector& Location);

	/** Negative values leave the corresponding field untouched. */
	void SetWaypointTiming(int32 SectionIndex, int32 WaypointIndex, float TravelTimeToNext, float WaitTime);

	/** Make the path run through a waypoint along Rotation's +X. Roll is ignored. */
	void SetWaypointDirection(int32 SectionIndex, int32 WaypointIndex, const FRotator& Rotation);

	/** Hand a waypoint's direction back to the automatic curve. */
	void ClearWaypointDirection(int32 SectionIndex, int32 WaypointIndex);

	/** Whether a waypoint sets its own direction. False for an invalid index. */
	bool HasCustomDirection(int32 SectionIndex, int32 WaypointIndex) const;

	/** Turn path-facing on or off for a section. Neither of these touches the curve - the path is
	 *  the same shape either way - so they mark dirty and broadcast without a rebuild. */
	void SetSectionAutoOrient(int32 SectionIndex, bool bAutoOrient);
	void SetSectionRotationOffset(int32 SectionIndex, const FRotator& RotationOffset);

	/**
	 * Turn tangent-relative rotation on or off for a section. Turning it on locks the target actor's
	 * current rotation relative to the path's start tangent, and turns path-facing off - the two
	 * would both drive rotation. Refused (returns false) when there is no actor or the path has no
	 * tangent yet, since there is then nothing to lock against.
	 */
	bool SetSectionKeepTangentRelative(int32 SectionIndex, bool bKeepTangentRelative);

	/** Read a section's tangent-relative toggle. False for an invalid section. */
	bool IsSectionKeepingTangentRelative(int32 SectionIndex) const;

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

	/** Path-driven rotation (path-facing or tangent-relative) for a timeline frame, read from the
	 *  same curve playback uses. False when the section drives no rotation or the path has no
	 *  direction at that frame, in which case the caller leaves the prim's rotation alone. */
	bool SampleRotationAtFrame(int32 SectionIndex, FFrameNumber Frame, FRotator& OutRotation) const;

	/** The same rotation, at the moment the prim sits on one waypoint. What the ghost previews, so
	 *  the preview and the recording can never disagree about where a waypoint points. */
	bool SampleRotationAtWaypoint(int32 SectionIndex, int32 WaypointIndex, FRotator& OutRotation) const;

	/** Index of the section whose frame range covers Frame, or INDEX_NONE. */
	int32 FindSectionForFrame(FFrameNumber Frame) const;

	/**
	 * Activating composes this take's current bake into the layout layer; deactivating evicts every
	 * bake it has authored and drops any recording in flight. The same contract as the camera takes:
	 * a bake is in USD exactly while its take is active.
	 */
	virtual void SetTakeActiveState(bool bNewActive) override;

	/** Starts recording when the path has changed since its last bake. Called by the timeline only
	 *  for the active take of the loaded shot. */
	virtual void OnPlaybackStarted() override;

	/** Super's deactivation evicts the bake and drops any recording; the broadcast then tears down
	 *  any editing session still pointed at it. */
	virtual void OnRemovedFromShot() override;

	/** A waypoint take always starts with its one section, which also opens the editor on it. */
	virtual void OnAddedToShot() override;

	/** Sections come with the take, never added by hand. */
	virtual bool AllowsManualSections() const override { return false; }

	virtual void RetargetFilePaths(TFunctionRef<FString(const FString&)> Remap) override;

	/** Moves the cached Transforms / BoneTransforms keys only. Sections span the shot from its start frame
	 *  (ApplyShotSpan), and a moved start would mark the waypoints dirty (SyncSectionsToShot). */
	virtual void ShiftFrames(int32 Delta) override;

	/** Cut every section's path at the split (FTheatreWaypointCurve::SplitAt) and keep this part's waypoints. The
	 *  second part's keep-tangent-relative rotation is re-expressed against its new start. Nothing is marked dirty:
	 *  the part plays exactly what its bake already holds. */
	virtual void OnShotSplit(int32 CutOffset, bool bSecondPart, const FString& ShotFolder) override;

	/** Fires when this take is removed from its shot. Anything editing it must stop. */
	FSimpleMulticastDelegate OnTakeRemoved;

	/** Fires after this take is activated or deactivated. */
	FSimpleMulticastDelegate OnActiveStateChanged;

	/** Re-apply the composed USD transform at the stage's current time to the actor this take
	 *  drives, undoing whatever a preview set on it. */
	void RestoreComposedPose() const;

	/** "prim : take" - both takes of one prim otherwise log identically. */
	FString GetLogLabel() const;

	/** The USD-generated actor this take drives, or null if the stage has not produced one.
	 *  Note GetGeneratedComponent may resolve to a COLLAPSED PARENT prim's component, in which case
	 *  this is that parent's actor rather than this prim's. */
	AActor* ResolveTargetActor() const;

	/** Fires whenever any section's waypoints or timings change. */
	FSimpleMulticastDelegate OnWaypointsChanged;

protected:
	/** Path-driven rotation at a path time - path-facing with its offset, or the tangent-relative
	 *  lock carried along the tangent. The one place that rule lives; both the frame and waypoint
	 *  samplers resolve their time and then come here. */
	bool ComposePathRotation(int32 SectionIndex, float Seconds, FRotator& OutRotation) const;

	/** Frame the tangent-relative lock is expressed in: +X along the start tangent. Only its value
	 *  at lock time and at evaluation time matter, and both are built the same way. */
	static FQuat MakeStartTangentFrame(const FVector& StartDirection);

	/**
	 * The prim's un-animated world rotation, read from USD's static (default-time) opinions only.
	 * What the offset applies to while the section drives neither path-facing nor the tangent lock.
	 *
	 * Read from USD rather than the actor, which would hand back the rotation this take set the
	 * frame before and compound the offset every frame. False when the prim cannot be resolved.
	 */
	bool ReadStaticRotation(FQuat& OutRotation) const;

	/** Evict one take file from the shot's layout layer. */
	void EvictTakeSublayer(UTheatreShots* Shot, const FString& TakeToEvict);

	/** Drop a section's cached curve so the next read rebuilds it. */
	void InvalidateCurve(int32 SectionIndex);

	/** Rebuild the curve and re-apply the section's span. Does not save. */
	void RefreshSectionTiming(int32 SectionIndex);

	/** Size a section to the whole shot. Waypoint sections are never resized to the authored path
	 *  length - the curve clamps past its end, so the prim holds at the last waypoint. */
	void ApplyShotSpan(FTheatreWaypointSection& Section) const;

	/** Re-span every section to the shot's current length. Marks the take dirty when the resize
	 *  exposes path the last bake never reached. Leaves sections alone on a corrupt shot length. */
	void SyncSectionsToShot();

	/** True, with a warning logged, when an edit named What must be refused because the take is inactive. */
	bool RefuseEditWhileInactive(const TCHAR* What) const;

private:
	friend class FWaypointCaptureWorker;

	/** Playback stopped under the running capture: finalize it on the next tick. */
	void HandleCaptureStopped();

	/** Drop the running capture without writing anything. */
	void DiscardCapture();

	/** This take's own recording. One per take, so several prims can record in the same pass. */
	TSharedPtr<FWaypointCaptureWorker> CaptureWorker;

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

	/** See GetSceneDataWaypointPayload. In memory only. */
	FString SceneDataWaypointPayload;
	int32 SceneDataWaypointPayloadVersion = 0;

};
