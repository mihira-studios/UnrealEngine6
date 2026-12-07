// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "TickableEditorObject.h"
#include "Containers/Map.h"
#include "Containers/Queue.h"
#include "Templates/Atomic.h"
#include "UObject/ObjectKey.h"
#include "StructUtils/StructView.h"
#include "Engine/Scene.h"

#include "TheatreTimeline.generated.h"

class ATheatreActor;
class UTheatreScene;
class UTheatreShots;
class ACineCameraActor;
class AUsdStageActor;
class UTheatreTakeBase;

/**
 * Playback state of the Timeline
 */
UENUM()
enum class ETheatrePlaybackState : uint8
{
	Stopped,
	Playing
};


DECLARE_MULTICAST_DELEGATE_TwoParams(FOnTheatreTimeChanged, FFrameNumber/*, NewFrame*/, FFrameNumber/*, PreviousFrame*/);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnTheatrePlaybackStateChanged, ETheatrePlaybackState, /*OldPlaybackState, */ ETheatrePlaybackState/*, NewPlaybackState*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FShotPayloadDelegate, UTheatreShots* /*Shot*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnOutlinerPrimSelectionChanged, const FString&/*, NewPrimPath*/);

/** A scene-view frame the saved clip playlist has nothing for: a pending new shot, or a shot lengthened past its saved
 *  frames. The viewport holds on the last real frame meanwhile. */
struct FTheatreSceneDraftGap
{
	TWeakObjectPtr<UTheatreShots> Shot;
	bool bNewShot = false;
	/** A new shot's length, or how many frames a lengthened shot has past its saved ones. */
	int32 Frames = 0;
};


/**
 * Theatre's Timeline Subsystem to control the playback
 */
UCLASS()
class THEATRE_API UTheatreTimeline : public UEditorSubsystem, public FTickableEditorObject
{
	GENERATED_BODY()
	
public:
	// UEditorSubsystem
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	
	// FTickableEditorObject
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickable() const override { return true; }
	virtual TStatId GetStatId() const override
	{
		RETURN_QUICK_DECLARE_CYCLE_STAT(UTheatreTimeline, STATGROUP_Tickables);
	}
	
	/* Get current shot */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category="TheatreTimeline|Data")
	UTheatreShots* GetCurrentShot() const { return CurrentShot; }
	
	/** Play the active takes */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "TheatreTimeline|Control")
	void Play();
	
	/** Pause the active takes */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "TheatreTimeline|Control")
	void Pause();
	
	/** Rewind the active takes */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "TheatreTimeline|Control")
	void Rewind();
	
	/** Stop playing the active takes and rewind them */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "TheatreTimeline|Control")
	void Stop();
	
	/** Set the current time to the given time */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "TheatreTimeline|Control")
	void SetCurrentTime(FFrameNumber InFrame);
	
	/** Get the current frame */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "TheatreTimeline|Control")
	FFrameNumber GetCurrentFrame() const { return CurrentFrame; }

	/** The (possibly fractional) time code this timeline last handed CurrentUsdStage->SetTime() --
	 *  i.e. the time USD-driven actors are actually posed at right now. During playback this runs
	 *  ahead of GetCurrentFrame() by the sub-frame remainder (see Tick's fractional refresh).
	 *  FCameraCaptureWorker pairs each per-render-frame camera sample with it, so a take can be
	 *  resampled onto whole frames exactly as the operator saw it. */
	double GetLastEvaluatedTimeCode() const { return LastEvaluatedTimeCode; }
	
	/** Get the current time */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "TheatreTimeline|Control")
	float GetPlayRate() const { return PlayRate; }
	
	/** Get the current time */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "TheatreTimeline|Control")
	float GetTargetFrameRate() const { return TargetFrameRate; }
	
	/** Get the frame range */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "TheatreTimeline|Control")
	FFrameNumber GetTimelineFrameRange() const { return EndFrame - StartFrame; }
	
	/** Get the start frame */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "TheatreTimeline|Control")
	FFrameNumber GetStartFrame() const { return StartFrame; }
	
	/** Get the end frame */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "TheatreTimeline|Control")
	FFrameNumber GetEndFrame() const { return EndFrame; }
	
	/** Set the start frame */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "TheatreTimeline|Control")
	void SetStartFrame(FFrameNumber NewStartFrame);
	
	/** Get the end frame */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "TheatreTimeline|Control")
	void SetEndFrame(FFrameNumber NewEndFrame);
	
	void SetViewRange(FFrameNumberRange NewRange);
	FFrameNumberRange GetViewRange() const { return ViewRange; }
		
	/** Get the start frame */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "TheatreTimeline|Control")
	ETheatrePlaybackState GetCurrentPlaybackState() const { return CurrentPlaybackState; }
	
	FOnOutlinerPrimSelectionChanged PrimSelectionChanged;
	
	/* Fires whenever the set of selected sections changes */
	FSimpleMulticastDelegate OnSectionSelectionChanged;

	/**
	 * Evaluate Take in place of its prim's active take, without activating it. Null clears.
	 *
	 * Only evaluation is redirected: the take is not composed into USD and is never asked to record.
	 * Does not re-evaluate - call ReevaluateCurrentFrame once the prim is ready for it.
	 */
	void SetPreviewTake(UTheatreTakeBase* Take);
	UTheatreTakeBase* GetPreviewTake() const { return PreviewTake.Get(); }

	/** Run take evaluation again at the current frame, without moving the playhead. */
	void ReevaluateCurrentFrame();

	/** Pose the stage and takes at Frame without moving the playhead or broadcasting a time change, e.g. to show the
	 *  frame under a dragged shot edge. Ignored while playing. ClearFramePreview puts them back on the current frame. */
	void PreviewFrame(FFrameNumber Frame);
	void ClearFramePreview();

protected:
	/* The Start Frame */
	FFrameNumber StartFrame = 0;
	
	/* The End Frame */
	FFrameNumber EndFrame = 120;
	
	/* The Current Frame */
	FFrameNumber CurrentFrame = 0;
	
	/* The Time Slider Range */
	FFrameNumberRange TimeSliderRange;
	
	/* Timeline range currently being viewed in the timeline widget */
	FFrameNumberRange ViewRange= FFrameNumberRange(-50, 200);
	
	/* The Target Frame Rate*/
	float TargetFrameRate = 24.0f;
	
	/* The Tracked Delta Time*/
	float TrackedDeltaTime = 0.f;

	int32 FrameExactHolds = 0;

	/* See GetLastEvaluatedTimeCode() */
	double LastEvaluatedTimeCode = 0.0;
	
	/* The Play Rate of the current thing */
	float PlayRate = 1.0f;
	
	/* Are we currently playing? */
	bool bIsPlaying = false;
	
	/* Are we currently evaluating a scene or a shot? */
	bool bEvaluatingScene = false;
	
	/* The Current Playback State */
	ETheatrePlaybackState CurrentPlaybackState = ETheatrePlaybackState::Stopped;
	
	/* The current scene asset */
	UPROPERTY(VisibleAnywhere, Category="TheatreTimeline|Data")
	UTheatreScene* CurrentScene;
	
	/* The current shot asset */
	UPROPERTY(VisibleAnywhere, Category="TheatreTimeline|Data")
	UTheatreShots* CurrentShot;
	
	/* The current selected shot asset */
	UPROPERTY(Transient, VisibleAnywhere, Category="TheatreTimeline|Data")
	UTheatreShots* SelectedShot;
	
	/* Selection set for sections */
	TArray<FStructView> SelectedSections;
	
private:
	struct FTheatreActorEvaluationSnapshot
	{
		TWeakObjectPtr<ATheatreActor> Actor;
		FFrameNumber Frame = 0;
		int64 Epoch = 0;
	};
	
	struct FTheatreEvaluationResult
	{
		TWeakObjectPtr<ATheatreActor> Actor;
		FVector NewLocation = FVector::ZeroVector;
		int64 Epoch = 0;
		bool bHasLocation = false;
	};
	
	/** Apply CurrentFrame: the stage first (at StageTimeCode, which may be fractional), then the takes.
	 *  Every path that moves the playhead or re-poses the stage goes through here, so a take that drives
	 *  its prim directly always lands after the stage. */
	void ApplyFrame(float StageTimeCode);

	/** Re-evaluates the stage at TimeCode, shielding the actively recorded camera (if any) from having
	 *  its own gamepad-driven pose stomped, and records TimeCode as LastEvaluatedTimeCode. */
	void RefreshStageTime(float TimeCode);

	/** Tell each prim's active take in the loaded shot that playback started. */
	void DispatchPlaybackStarted();

	/** The take evaluated for Prim: the preview take when it belongs to that prim, else the active one. */
	UTheatreTakeBase* GetEvaluatedTakeForPrim(const UTheatreShots* Shot, const FString& Prim) const;

	TWeakObjectPtr<UTheatreTakeBase> PreviewTake;

	/** The stage is posed at a PreviewFrame rather than at CurrentFrame. */
	bool bFramePreviewActive = false;

	void BeginSceneDraft();
	void EndSceneDraft();
	/** Recompute the draft layout and timeline end after an edit, count it and notify the scene view. */
	void OnSceneDraftEdited();
	/** Stage time showing scene time TimeCode while a draft exists (or a shot's end is dragged): the same frame of its
	 *  shot in the saved playlist, held on the last real frame past it. In the scene view otherwise TimeCode itself,
	 *  except on a shot's last frame, which is held whole (no blend across the cut). OutGap gets what the frame can't
	 *  show. */
	float MapSceneDraftTime(float TimeCode, TOptional<FTheatreSceneDraftGap>& OutGap) const;
	/** Save the scene asset as it is in memory. SaveScene does this only when there is no scene draft. */
	void WriteSceneAsset();
	/** Delete a shot's folder (stagelib.delete_shot_files) and its Unreal asset - a shot Apply created but couldn't add
	 *  to the playlist. OutLeftBehind gets what stayed. */
	void DeleteShotFilesAndAsset(UTheatreShots* Shot, const FString& SceneRootPath, TArray<FString>& OutLeftBehind);

	/** False when Name is taken by a draft or saved shot, a shot folder or a shot asset. */
	bool IsShotNameFree(const FString& Name) const;
	/** The first camera under /world/<seq>/cameras that isn't the scene camera; empty when there is none. */
	FString FindDefaultActiveCamera() const;
	/** Apply: mirror Source's folder as NewName and save a copy of its asset, FrameCount frames long, with its paths
	 *  re-pointed. The copied files keep Source's saved length. A SplitOffset above 0 makes the second half of a split:
	 *  every frame in the copied files and in its takes moves SplitOffset earlier. Null on failure (nothing is left
	 *  behind). */
	UTheatreShots* CreateDuplicateShotAsset(UTheatreShots* Source, const FString& NewName, int32 FrameCount, FText& OutError, int32 SplitOffset = 0);
	/** Apply: create a new shot's USD files, clip and saved asset from its draft stand-in. Null on failure. */
	UTheatreShots* CreateNewShotAsset(const UTheatreShots* Draft, FText& OutError);
	/**
	 * ApplySceneDraft for a scene whose timeline is stored in USD (scene format 3, beta blocker 2; doc 117 section 5):
	 * TheatreSceneData::PlanShotStructureApply's steps - additive writes, then the playlist (the ONE commit point), then
	 * deletions; a failure before or at the playlist undoes every step already done and leaves the whole draft pending
	 * (all or nothing, unlike format 2's partial apply). After the commit the draft's in-memory shots become the scene's
	 * (no uasset is created: the downgrade uasset is refreshed from memory), each created shot is re-read from the
	 * sidecar, the uassets are refreshed and those of shots that left the scene deleted.
	 */
	bool ApplySceneDraftToSceneData(FText* OutError);

	/** The saved shot list when the draft began; also keeps deleted saved shots alive until Apply deletes them. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTheatreShots>> DraftSavedShots;
	/** Saved length and saved scene start of each shot in DraftSavedShots. */
	TMap<const UTheatreShots*, int32> DraftSavedFrameCounts;
	TMap<const UTheatreShots*, FFrameNumber> DraftSavedStarts;
	/** Pending copies and the saved shot each one copies (and plays until Apply). */
	TMap<const UTheatreShots*, TObjectPtr<UTheatreShots>> DraftSourceOf;
	/** Pending new shots. */
	TSet<const UTheatreShots*> DraftNewShots;
	/** Stand-ins for renamed saved shots (also in DraftSourceOf, mapped to the shot they rename). */
	TSet<const UTheatreShots*> DraftRenames;
	/** Pending second halves of splits (also in DraftSourceOf, mapped to the shot they were split from) and how many
	 *  frames into that shot each one starts. */
	TMap<const UTheatreShots*, int32> DraftSplitOffsets;
	/** Pending new shots made by DraftAddCatalogShot and their catalog shot uuids (doc 136). FObjectKey, not a raw
	 *  pointer: a deleted pending shot's address may be reused by a later manual add in the same draft. */
	TMap<FObjectKey, FString> DraftCatalogShotIds;

	TOptional<FTheatreSceneDraftGap> ShownSceneDraftGap;
	TWeakObjectPtr<UTheatreShots> ResizePreviewShot;
	int32 ResizePreviewFrameCount = 0;
	bool bSceneDraftActive = false;

	// Async Playback Evaluation
	void DispatchEvaluations(FFrameNumber InFrame);
	void EvaluateSnapshot(FTheatreActorEvaluationSnapshot Snapshot);
	void ProcessEvaluationResults();
	void InvalidateEvaluations();
	
protected:
	/* Async evaluation results (MPSC: workers enqueue, game thread dequeues) */
	TQueue<FTheatreEvaluationResult, EQueueMode::Mpsc> EvaluationResults;
	
	/* Increment to invalidate in-flight async evaluation jobs when time/state changes */
	FThreadSafeCounter64 EvaluationEpoch;
	
	/* Is this in Scene Mode or Shot Mode */
	bool bIsInSceneMode = true;
	
public:
	/* Fires when the current time on the Timeline changes */
	FOnTheatreTimeChanged OnTheatreTimeChanged;
	
	/* Fires when the current playing state changes */
	FOnTheatrePlaybackStateChanged OnTheatrePlaybackStateChanged;
	
	/* Fires when a shot is loaded */
	FShotPayloadDelegate OnShotLoaded;

	/* Fires when the current shot is unloaded (exit to scene view / set design). GetCurrentShot() is
	 * already null by the time it fires. Shot-scoped viewport state (marks, paths, handles) must tear
	 * down here - OnShotLoaded only covers shot-to-shot switches. */
	FShotPayloadDelegate OnShotUnloaded;

	/* Flag indicating if a section is currently recording */
	bool bIsRecording = false;

	/** A capture that samples on OnTheatreTimeChanged (waypoint recording) holds this for its lifetime: playback then steps
	 *  through every frame instead of dropping frames when it falls behind. (Camera / VCam captures sample per render frame.) */
	void AddFrameExactHold() { ++FrameExactHolds; }
	void RemoveFrameExactHold() { FrameExactHolds = FMath::Max(0, FrameExactHolds - 1); }

	/** True while something needs every timeline frame (a recording); otherwise Tick drops frames to stay real-time. */
	bool NeedsEveryFrame() const;

private:
	/* Store for all the shots this scene contains */
	TArray<TObjectPtr<UTheatreShots>> Shots;
	
	class AUsdStageActor* CurrentUsdStage = nullptr;
	
public:	
	/* Get current scene */
	UTheatreScene* GetScene() const { return CurrentScene; }
	
	/* Set the current scene */
	void SetCurrentScene(UTheatreScene* NewScene) { CurrentScene = NewScene; }
	
	/* Set the current shot */
	void SetCurrentShot(UTheatreShots* NewShot) { CurrentShot = NewShot; }

	/** CreateShot's default-camera rule (FindDefaultActiveCamera), for building shots outside LoadScene (4.0.1: the
	 *  scene upgrade's uasset refresh, TheatreSceneData::StampUassetsAfterUpgrade). */
	FString GetDefaultActiveCamera() const { return FindDefaultActiveCamera(); }
	
	/* Add a prim to the shot's timeline */
	void AddPrimToCurrentShot(const FString& PrimPath);
	
	/* Get current shot */
	UTheatreShots* GetSelectedShot() const { return SelectedShot; }
	
	/* Set the current shot */
	void SetSelectedShot(UTheatreShots* NewShot) { SelectedShot = NewShot; }
	
	/*Updates section selection list */
	void OnSectionSelected(const FStructView& Section);
	const TArray<FStructView>& GetSelectedSections() const;
	void ClearSectionSelection();
	
	/* Add an actor to the current shot's timeline */
	ATheatreActor* AddActor(const FString& PrimPath, const FVector& Location, const FRotator& Rotation, bool bIsCamera = false);
	
	/* Get the TheatreActor linked to the given prim */
	ATheatreActor* GetActorForPrim(const FString& PrimPath);
	
	/* Update the TheatreActors linked to the Prims in the current shot */
	void UpdateShotActors();

	/**
	 * Scan the current USD stage for chr/camera slot prims not yet present in the
	 * current shot's ShotPrims, and add whichever are missing. Safe to call repeatedly -
	 * prims already in the shot are left untouched. Called on shot load, and again any
	 * time a resync suggests a new camera/character may have appeared (see OnUsdPrimChanged).
	 */
	void SyncMissingPrimsToShot();
	
	bool LoadScene();
	bool CreateScene(const FString& SceneAssetPath);
	
	/** Saves the scene asset and the USD stage (UTheatreStatics::SaveStage, flushing pending Camera Console edits). The Save buttons. */
	void SaveScene();

	/** Saves the scene asset only - for the frame-range setters, which run on every spin/drag tick. */
	void SaveScenePackage();
	


	/**
	 * Scene draft. In the scene view, moving, deleting and resizing shots change the scene's shot list and the shots'
	 * lengths in memory only, starting from a snapshot of the saved state taken on the first edit. The timeline shows
	 * and plays the draft at once: each draft frame shows the same frame of its shot in the saved clip playlist
	 * (MapSceneDraftTime). ApplySceneDraft writes everything with one playlist rebuild; DiscardSceneDraft returns to the
	 * snapshot. While a draft exists the scene view can't be left (CanLeaveCurrentShot) and nothing saves the scene.
	 */
	bool HasSceneDraft() const { return bSceneDraftActive; }

	/**
	 * Changes the draft would write: one per new shot, copy, split, rename, resized shot and deleted shot, plus one
	 * when the saved shots' order changed. A split counts once (its first part's shorter length is part of it). An edit that puts things back lowers it; at zero the draft closes itself.
	 */
	int32 GetSceneDraftEditCount() const;

	/** Shot's length in the saved state while a draft exists; unset for no draft or a shot not saved. */
	TOptional<int32> GetSavedFrameCount(const UTheatreShots* Shot) const;

	/** Move Shot to NewIndex in the draft (counted in the list without it). Scene view only. */
	bool DraftMoveShot(UTheatreShots* Shot, int32 NewIndex, FText* OutError = nullptr);

	/** Take Shot out of the draft. When the draft is applied a saved shot leaves the playlist and its Unreal asset is
	 *  deleted; its USD folder stays on disk as it is. */
	bool DraftDeleteShot(UTheatreShots* Shot, FText* OutError = nullptr);

	/** Give Shot NewFrameCount frames in the draft (at least 2). Only the end moves: it keeps starting at 1001. */
	bool DraftResizeShot(UTheatreShots* Shot, int32 NewFrameCount, FText* OutError = nullptr);

	/**
	 * Put a copy of Shot right after it in the draft, named "<name>-<n>" (lowest n free as a shot, a shot folder and a
	 * shot asset). Until Apply it is an unsaved in-memory copy that plays the saved shot it copies; Apply mirrors that
	 * shot's folder (stagelib.duplicate_shot_files) and saves the asset. Returns the copy, or null with OutError set.
	 */
	UTheatreShots* DraftDuplicateShot(UTheatreShots* Shot, FText* OutError = nullptr);

	/**
	 * Add an empty shot of DurationSeconds (snapped to whole frames) at the end of the draft. Until Apply it is an
	 * unsaved in-memory shot with nothing to play; Apply creates its USD files, clip and asset. Returns the shot, or
	 * null with OutError set (e.g. the name isn't a valid shot name, or is taken by a shot, a shot folder or a shot asset).
	 * KnownDefaultCamera: the caller's own GetDefaultActiveCamera() result, for a batch of adds - finding it lists every
	 * prim of the stage (one Python call), so a batch asks once instead of once per shot. Null = look it up (Add Shot).
	 */
	UTheatreShots* DraftAddShot(const FName& ShotName, float DurationSeconds, FText* OutError = nullptr, const FString* KnownDefaultCamera = nullptr);

	/**
	 * DraftAddShot for a shot planned from the warehouse catalog (doc 136 section 5): exactly FrameCount frames (at
	 * least 2; both ends included, as GetFrameCount), and CatalogShotId, the catalog's shot uuid, which Apply stores in
	 * the shot's record as theatre:shot:catalogId. Only on a scene whose timeline is stored in USD (scene format 3):
	 * anywhere else the id would have nowhere to go, so it is refused. Null with OutError set on refusal (nothing added).
	 */
	UTheatreShots* DraftAddCatalogShot(const FName& ShotName, int32 FrameCount, const FString& CatalogShotId, FText* OutError = nullptr,
		const FString* KnownDefaultCamera = nullptr);

	/**
	 * Rename Shot in the draft. A saved shot is stood in for by an unsaved copy under the new name that plays it until
	 * Apply; Apply moves its folder to the new name (stagelib.duplicate_shot_files: shot-named files renamed, links into
	 * the folder re-pointed, then the old folder removed), recreates its asset under the new name and deletes the old
	 * one. Files elsewhere that point into its old folder are not re-pointed. Renaming a stand-in back to its saved name
	 * cancels the rename. Returns the shot now in the draft under NewName, or null with OutError set.
	 */
	UTheatreShots* DraftRenameShot(UTheatreShots* Shot, const FString& NewName, FText* OutError = nullptr);

	/** Why Name can't be used for a new shot (empty when it can): a shot in the draft, a saved shot deleted or renamed in
	 *  the draft, the folder of a deleted shot (its files stay on disk) or another folder, or a shot asset. */
	FText GetShotNameTakenReason(const FString& Name) const;

	/** Why Name isn't a valid shot name (empty when it is): it must start with a letter (A-Z, a-z), then letters, digits,
	 *  '-' and '_' only. The name becomes a folder, file names and an asset package. */
	static FText GetShotNameFormatProblem(const FString& Name);

	/** False with a reason when Shot can't be renamed to NewName: not a valid shot name, or taken by a shot, a shot
	 *  folder or a shot asset. Renaming a stand-in back to its saved name is allowed. */
	bool CanRenameShot(const UTheatreShots* Shot, const FString& NewName, FText* OutReason = nullptr) const;

	/**
	 * Split Shot at CutFrame (shot-local: its own frames start at 1001) in the draft. The shot keeps its name and its
	 * frames before the cut; a pending second half named "<name>-s<n>" (lowest n free) follows it and plays the saved
	 * shot from the cut. Apply mirrors the shot's folder for the second half with every frame moved CutFrame - 1001
	 * earlier (stagelib.split_shot_files), so the cut plays at 1001, and moves its takes' stored frames the same way.
	 * Returns the second half, or null with OutError set.
	 */
	UTheatreShots* DraftSplitShot(UTheatreShots* Shot, FFrameNumber CutFrame, FText* OutError = nullptr);

	/** False with a reason when Shot can't be split at CutFrame (shot-local): the cut must leave both parts at least
	 *  two frames, and the shot must be saved with no unapplied edit of its own (resize, move, rename, copy, new). */
	bool CanSplitShot(const UTheatreShots* Shot, FFrameNumber CutFrame, FText* OutReason = nullptr) const;

	/** A pending copy: true, and the saved shot it copies. */
	bool IsDraftCopy(const UTheatreShots* Shot) const { return bSceneDraftActive && DraftSourceOf.Contains(Shot) && !DraftRenames.Contains(Shot) && !DraftSplitOffsets.Contains(Shot); }
	/** Either part of an unapplied split: the pending second half, or the saved shot it was split from. */
	bool IsDraftSplit(const UTheatreShots* Shot) const;
	/** A stand-in for a saved shot renamed in the draft. */
	bool IsDraftRename(const UTheatreShots* Shot) const { return bSceneDraftActive && DraftRenames.Contains(Shot); }
	/** A pending new shot. */
	bool IsDraftNewShot(const UTheatreShots* Shot) const { return bSceneDraftActive && DraftNewShots.Contains(Shot); }
	/** A saved shot whose place among the other saved shots changed in the draft. */
	bool IsDraftMoved(const UTheatreShots* Shot) const;
	/** Frames of Shot that exist in the saved playlist: its saved length, a pending copy's source's saved length, 0 for
	 *  a pending new shot. Its current length when there is no draft. */
	int32 GetPlayableFrameCount(const UTheatreShots* Shot) const;

	/** Set by every stage-time refresh in the scene view: what the frame being shown can't show, if anything. */
	const TOptional<FTheatreSceneDraftGap>& GetShownSceneDraftGap() const { return ShownSceneDraftGap; }

	/** While Shot's end is dragged: lay it out FrameCount frames long for the preview, so frames past its block show it
	 *  (held on its last real frame) instead of the next shot. Unset clears. */
	void SetResizePreviewLength(UTheatreShots* Shot, TOptional<int32> FrameCount);

	/**
	 * Write the draft: re-flatten every shot whose length changed (no playlist write), rebuild the clip playlist once in
	 * the draft's order and save the scene, then delete the removed shots' Unreal assets (their USD folders stay). A failing step stops
	 * Apply: what finished is kept and written (the playlist always matches the shot files) and the rest stays in the
	 * draft. Returns false with OutError set when anything failed.
	 */
	bool ApplySceneDraft(FText* OutError = nullptr);

	/** Drop the draft: the shot list and lengths go back to the saved state. */
	void DiscardSceneDraft();

	/** Fires after a scene-draft edit, Apply or Discard; the scene view redraws its shots. */
	FSimpleMulticastDelegate OnSceneDraftChanged;

	UTheatreShots* LoadShot(const FName& ShotName);
	bool BufferShot();
	bool UnloadShot();

	/**
	 * False while leaving the current view must not happen: in a shot, while a GenAnim bake runs (exiting would
	 * flatten/unload the shot under the bake and play the old take in scene mode); in the scene view, while a scene
	 * draft is unapplied (opening a shot, Set Design or a render would work on files the draft doesn't match).
	 * OutReason (optional) gets a user-facing reason. Every "leave the shot" entry point checks this - the Scene button and the Set/Shot
	 * Design switch are disabled on it, ExitToSceneView and LoadShot refuse on it. UnloadShot itself does not
	 * (the baker also cancels on OnShotUnloaded as a backstop for anything that bypasses the entry points).
	 */
	bool CanLeaveCurrentShot(FText* OutReason = nullptr) const;

	/**
	 * Run exit_shot for the CURRENT shot on StagePath (the scene root): saves the shot's edits, re-flattens its lay
	 * into the clip, puts the root back to [scene_clips, master]. The ONE place the ExitShot arguments (master start,
	 * shot start / end frames, active camera) are worked out - STheatreTimeline::ExitToSceneView and
	 * LeaveShotBeforeStageChange both call it. Does NOT check CanLeaveCurrentShot and does not unload the shot;
	 * returns false (OutError = why) with no current shot or when exit_shot fails.
	 */
	bool ExitCurrentShot(const FString& StagePath, FString* OutError = nullptr);

	/**
	 * Render from inside a shot (2026-12-04): exit_shot's steps 1 and 2 WITHOUT its composition swap - save the shot's
	 * edits (SaveScene), re-flatten its clip with the active-camera bake (add_shot_clip) and rebuild the clip playlist
	 * (rebuild_scene_clips) - so the render child, which reads the saved clip, renders the shot as it is now. The shot
	 * stays entered. Returns false (OutError = why) with no current shot or when a step fails.
	 */
	bool RefreshCurrentShotClip(FString* OutError = nullptr);

	/**
	 * The stage is about to close or switch (editor shutdown, opening another scene): leave the current shot
	 * the normal way FIRST - exit_shot saves the shot's edits, re-flattens + upserts its clip, puts the scene root
	 * back to [scene_clips, master] and the edit target on master - so nothing that saves layers on the way
	 * out can write the scene root in its Shot-mode form (the 2026-10-23 sc_02 bug).
	 *
	 * Then always runs exit_shot_design, so the root ends in its Set Design form ([master], as on disk).
	 * No-op (true) when no shot is entered. If the shot cannot be left (recording / bake running) or exit_shot
	 * fails, logs an error and relies on that exit_shot_design, which also strips every shot lay from the root
	 * IN MEMORY: the shot's edits/clip may then be stale, but the root is never left holding a lay.
	 * Blocks the stage actor's notice listening while it runs: the stage is going away, so rebuilding every UE
	 * component for the exit composition would only delay the close.
	 * Does not unload the shot once engine exit is requested (the UI listening to OnShotUnloaded may already be
	 * torn down); otherwise unloads it, as ExitToSceneView does.
	 */
	bool LeaveShotBeforeStageChange(const TCHAR* Why);

	/** Reflection entry point for the Theatre.exe launcher (TheatreEditorRun.cpp), which links no plugin
	 *  module: called after the tick loop ends and before it closes USD stages. */
	UFUNCTION()
	void LeaveShotForEditorShutdown();

	/**
	 * The scene layout: set Shot->StartFrame for every shot in CurrentScene. The first shot starts at 0 and each next
	 * one on the frame after the previous one's last (StartFrame + GetFrameCount()) - the layout the clip playlist uses
	 * (stagelib._clip_layout). Must NOT trust persisted StartFrame values - call before any frame-offset math.
	 */
	void RecomputeShotStartFrame();

	/** The scene's last frame: the last shot's last frame in the layout above (0 for an empty scene). */
	FFrameNumber GetSceneEndFrame() const;

	/**
	 * Returns the shot whose [StartFrame, StartFrame + GetFrameCount()) covers Frame,
	 * or nullptr if none matches (eg, frame is beyond the last shot)
	 */
	UTheatreShots* GetShotForMasterFrame(FFrameNumber Frame) const;
	
	/**
	 * Switch the USD stage actor to SceneStagePath, find and possess cam_<scope>'s
	 * OWN generated CineCamera actor (it always resolves to whichever shot's
	 * ActiveCamera was baked into the composed clip -- see
	 * animlib._bake_active_camera_to_clip), lock the viewport to it, and register
	 * the per-frame re-possession-validity check. Call from STheatreTimeline
	 * after UpdateMasterClips succeeds.
	 */
	void EnterSceneMode(const FString& SceneStagePath);

	/**
	 * Undo everything EnterSceneMode did; remove delegate, release viewport locks.
	 * Call when user opens a shot from scene mode.
	 */
	void ExitSceneMode();

	/**
	 * Put the viewport on the camera last chosen in a shot (the active camera of the last shot unloaded), or, with
	 * none, the first camera under /world/<scope>/cameras. Called on leaving Shot Design for Set Design, where
	 * cam_<scope> has no clips left to follow. Returns the camera piloted, or nullptr.
	 */
	AActor* PilotLastShotCamera();

	/**
	 * Re-flatten and re-key every shot's clip from its saved lay + edits, exactly as leaving that shot does
	 * (add_shot_clip: flatten, cam_<scope> bake, per-shot overrides keyed, manifest regenerated). For shots last left
	 * before a keying change (light settings, shot moves in master's xform form). Refused inside a shot (its edits may
	 * be unsaved; leaving it rebuilds its clip anyway). Returns the number of shots rebuilt, or -1 with OutError.
	 * Console: Theatre.RebuildSceneClips.
	 */
	int32 RebuildSceneClips(FString& OutError);

	/** True while the viewport is on a live camera this subsystem put there (cam_<scope> or PilotLastShotCamera's). */
	bool IsSceneCameraPossessed() const { return PossessedSceneCameraActor.IsValid(); }

	/** Prim path of the active camera of the last shot unloaded; empty until a shot with one is left. */
	const FString& GetLastShotCameraPrim() const { return LastShotCameraPrim; }

	/**
	 * Per explicit user request: remember a manually-dialed Focus Distance for a camera "for the
	 * current session, no need to save it to USD" -- a lightweight, in-memory, session-scoped
	 * override, distinct from (and NOT a replacement for) actually persisting to USD, which stays
	 * disabled pending the "which layer wins" investigation (CameraConsoleCameraAccess.h's
	 * CommitLensIntrinsicsToUsd). Lives here, on the session-lived UEditorSubsystem, rather than on
	 * UTheatreShots (per-shot, recreated per shot) or FCameraConsoleState (TheatreCameraConsole
	 * module, which Theatre/TheatreTimeline cannot depend on) -- this is the one place both
	 * UTheatreShots::FixUpDegenerateCameraFocusDistances (Theatre) and the Lens pill/scrub bar
	 * (TheatreCameraConsole, which already depends on Theatre) can both reach. Keyed by camera USD
	 * prim path, value in cm (matching UCineCameraComponent::FocusSettings.ManualFocusDistance's own
	 * units) so no conversion is needed at either end.
	 */
	TMap<FString, float> ManualFocusDistanceOverridesCm;

public:
	/** Records NewValueCm as the remembered override for CameraPrimPath -- called from the Lens
	 *  pill/scrub bar whenever the operator manually dials Focus Distance (SetLensFocusDistanceMetres,
	 *  CameraConsoleCameraAccess.h). See ManualFocusDistanceOverridesCm's own comment for why this
	 *  exists and where it lives. */
	void RememberManualFocusDistance(const FString& CameraPrimPath, float NewValueCm)
	{
		if (!CameraPrimPath.IsEmpty())
		{
			ManualFocusDistanceOverridesCm.Add(CameraPrimPath, NewValueCm);
		}
	}

	/** Returns the remembered override for CameraPrimPath, or an unset TOptional if the operator has
	 *  never manually dialed this camera's Focus Distance this session. Called from
	 *  UTheatreShots::FixUpDegenerateCameraFocusDistances in place of the flat 250m default whenever
	 *  a remembered value exists. */
	TOptional<float> GetRememberedManualFocusDistance(const FString& CameraPrimPath) const
	{
		if (const float* Found = ManualFocusDistanceOverridesCm.Find(CameraPrimPath))
		{
			return *Found;
		}
		return TOptional<float>();
	}

private:
	/**
	 * Per-Frame handler: cam_<scope>'s transform/intrinsics update themselves
	 * automatically as CurrentUsdStage->SetTime() re-evaluates the composed
	 * stage (same mechanism as any other time-sampled prim) -- no manual copy
	 * needed. This only re-validates that PossessedSceneCameraActor is still
	 * the correct, live actor, re-resolving and re-possessing if a value-clip
	 * active-switch caused the USD stage to destroy/regenerate it. Cheap
	 * (IsValid check) in the common case where nothing changed.
	 */
	void OnSceneModeFrameChanged(FFrameNumber OldFrame, FFrameNumber NewFrame);

	/**
	 * Resolve cam_<scope>'s generated actor on SceneStageActor's composed
	 * stage (the fixed-path scene camera every shot's clip bakes its
	 * approved camera's values onto -- see
	 * animlib._bake_active_camera_to_clip). Returns nullptr if the stage
	 * isn't loaded, cam_<scope> has no generated UCineCameraComponent yet, or
	 * MVL_SCOPE is unset.
	 */
	AActor* FindSceneCameraActor() const;

	/** Shared cam_<scope> prim-path construction -- FindDefaultActiveCamera, SyncMissingPrimsToShot,
	 * and FindSceneCameraActor all need the exact same string; this was previously
	 * reconstructed independently at each call site (and broke at two of them --
	 * see git history around 2026-08-06). One canonical implementation now. */
	static FString GetSceneCameraPrimPath(const FString& SeqName);
	
	/**
	 * Lock / unlock the perspective viewport to the given actor.
	 * Pass nullptr to release the lock.
	 */
	void SwitchViewportToActor(AActor* Actor);

	/**
	 * A USD stage resync (recording a take, adding a camera/character, etc.) can mean a
	 * new chr/camera slot prim just appeared on stage. On any resync under the current
	 * scope's chr/ or cameras/ scope, re-run SyncMissingPrimsToShot so newly created
	 * prims show up in the current shot immediately instead of only at next shot-open.
	 */
	void OnUsdPrimChanged(const FString& PrimPath, bool bResync);

	/** Bind OnUsdPrimChanged to the given stage actor, rebinding if it changed since last time. */
	void EnsureBoundToStage(AUsdStageActor* StageActor);

	/* Stage actor whose OnPrimChanged we're currently bound to, and the binding handle. */
	TWeakObjectPtr<AUsdStageActor> ObservedStageActor;
	FDelegateHandle PrimChangedHandle;

	/** Backstop for LeaveShotBeforeStageChange on ObservedStageActor's OnPreStageChanged (fires before the
	 *  stage closes or is replaced, by any path). Bound/unbound beside PrimChangedHandle. */
	void OnObservedStagePreChanged();
	FDelegateHandle PreStageChangedHandle;

	/** Re-entry guard: exit_shot's own composition change must not re-trigger the leave. */
	bool bLeavingShotForStageChange = false;

	/** Set when the shot's composition was left during engine exit WITHOUT unloading it (see
	 *  LeaveShotBeforeStageChange), so the stage-close backstop does not run exit_shot a second time. */
	TWeakObjectPtr<UTheatreShots> ShotLeftDuringExit;
	
	/**
	 * cam_<scope>'s own generated actor, possessed directly -- NOT a separate
	 * proxy actor. Weak: we don't own its lifetime, the USD stage actor does,
	 * and a value-clip active-switch can legitimately destroy/regenerate it
	 * out from under us (OnSceneModeFrameChanged re-validates this).
	 */
	TWeakObjectPtr<AActor> PossessedSceneCameraActor;

	/** See GetLastShotCameraPrim. Set by UnloadShot. */
	FString LastShotCameraPrim;

	/**
	 * Handle returned by OnTheatreTimeChanged.AddUObject() in EnterSceneMode,
	 * stored so ExitSceneMode can remove the exact binding.
	 */
	FDelegateHandle SceneModeTimeHandle;
	
	/* Cached Usd Stage Actor set in EnterSceneMode for use in OnSceneModeFrameChanged */
	UPROPERTY(Transient)
	TObjectPtr<AUsdStageActor> SceneStageActor;
};
